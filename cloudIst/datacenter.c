#include "datacenter.h"
#include "datacenter_utils.h"

#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <unistd.h>

#include "../common/protocol.h"


static pthread_mutex_t print_lock = PTHREAD_MUTEX_INITIALIZER;

void datacenter_printf(const char *format, ...) {
  va_list args;

  pthread_mutex_lock(&print_lock);

  va_start(args, format);
  vprintf(format, args);
  va_end(args);

  fflush(stdout);

  pthread_mutex_unlock(&print_lock);
}

void * datacenter_vm_wait_thread(void *arg) {
  DataCenter *dc = (DataCenter *) arg;

  while (1) {
    // Read running under the same lock used when shutdown changes it.
    pthread_mutex_lock(&dc->lock);
    int should_stop = !dc->running;
    pthread_mutex_unlock(&dc->lock);

    if (should_stop)
      break;

    int wstatus = 0;
    pid_t term_pid = waitpid(-1, &wstatus, 0);

    if (term_pid == -1 && errno == EINTR)
      continue;

    if (term_pid > 0) {
      vm_destroy(dc, term_pid);
    } else if (errno == ECHILD) {
      // No child is available; pause to avoid spinning while the waiter is idle.
      // There's a better way to do this, but it requires more complex synchronization.
      sleep(1);
    } else {
      perror("Failed to wait for VM");
      sleep(1);
    }
  }

  // Go backwards through the reservations to wait for all VMs to finish, since
  // removing reservations from the front of the list will shift the remaining reservations down.
  size_t i = dc->num_reservations;
  while (i > 0) {
    i--;
    wait_for_all_vms(dc, &dc->reservations[i]);
  }

  return NULL;
}

int datacenter_init(DataCenter *dc) {
  if (dc == NULL)
    return 1;

  dc->local_cores = 0;
  dc->servers = NULL;
  dc->num_servers = 0;
  dc->num_vm_types = 0;
  dc->num_reservations = 0;

  int init_error = pthread_mutex_init(&dc->lock, NULL);
  if (init_error != 0) {
    fprintf(stderr, "Failed to initialize Data Center mutex: %s\n",
            strerror(init_error));
    return 1;
  }

  dc->running = 1;
  init_error = pthread_create(&dc->waiter_tid, NULL, datacenter_vm_wait_thread, (void*) dc);
  if (init_error != 0) {
    fprintf(stderr, "Failed to create VM waiting thread: %s\n",
            strerror(init_error));
    pthread_mutex_destroy(&dc->lock);
    return 1;
  }

  return 0;
}

void datacenter_destroy(DataCenter *dc) {
  // Set the stop flag under the lock so the waiter sees it consistently.
  pthread_mutex_lock(&dc->lock);
  dc->running = 0;
  pthread_mutex_unlock(&dc->lock);

  pthread_join(dc->waiter_tid, NULL);

  for (size_t i = 0; i < dc->num_servers; i++) {
    for(size_t j = 0; j < dc->servers[i].num_hosted_vms; j++){
      free(dc->servers[i].hosted_vms[j]);
    }
  }
  free(dc->servers);
  pthread_mutex_destroy(&dc->lock);
}

int datacenter_configure(DataCenter *dc, size_t num_servers, const Resources *resources_per_server, size_t local_cores) {
  if (dc == NULL || resources_per_server == NULL || num_servers == 0 ||
      num_servers > SIZE_MAX / sizeof(Server) || local_cores == 0 ||
      resources_per_server->ram == 0 || resources_per_server->disk == 0 ||
      !isfinite(resources_per_server->cpu) || resources_per_server->cpu <= 0.0) {
    fprintf(stderr, "Invalid configuration values.\n");
    return 1;
  }

  pthread_mutex_lock(&dc->lock);
  if (dc->servers != NULL) {
    pthread_mutex_unlock(&dc->lock);
    return 1;
  }

  Server *servers = calloc(num_servers, sizeof(*servers));
  if (servers == NULL) {
    pthread_mutex_unlock(&dc->lock);
    fprintf(stderr, "Failed to allocate memory for servers.\n");
    return 1;
  }

  for (size_t i = 0; i < num_servers; i++) {
    servers[i].id = i + 1;
    servers[i].total = *resources_per_server;
    servers[i].available = *resources_per_server;
  }

  dc->servers = servers;
  dc->num_servers = num_servers;
  dc->local_cores = local_cores;
  pthread_mutex_unlock(&dc->lock);
  return 0;
}

int datacenter_get_specs(DataCenter *dc, size_t *num_servers, Resources *resources_per_server){
  if (dc == NULL || num_servers == NULL || resources_per_server == NULL) { //nao configurado
        return 1;
    }

    if (pthread_mutex_lock(&dc->lock) != 0) {
        return 1;
    }

    int configured = dc->servers != NULL && dc->num_servers > 0;

    if (configured) {
        *num_servers = dc->num_servers;
        *resources_per_server = dc->servers[0].total;
    }

    pthread_mutex_unlock(&dc->lock);

    return configured ? 0 : 1;
}

int datacenter_define_VM(DataCenter *dc, VMType *type){
    if (dc == NULL || type == NULL || type->id[0] == '\0' ||
        memchr(type->id, '\0', sizeof(type->id)) == NULL ||
        memchr(type->exec_path, '\0', sizeof(type->exec_path)) == NULL ||
        memchr(type->input_folder, '\0', sizeof(type->input_folder)) == NULL ||
        type->required.ram == 0 || type->required.disk == 0 ||
        !isfinite(type->required.cpu) || type->required.cpu <= 0.0) {
        return 1;
    }

    if (!file_exists(type->exec_path)) {
        fprintf(stderr, "Invalid executable path %s.\n", type->exec_path);
        return 1;
    }

    if (!path_exists(type->input_folder)) {
        fprintf(stderr, "Invalid input folder %s.\n", type->input_folder);
        return 1;
    }

    pthread_mutex_lock(&dc->lock);
    if(VMType_exists(dc, type->id) != NULL){
        pthread_mutex_unlock(&dc->lock);
        fprintf(stderr, "VM type with id %s already exists.\n", type->id);
        return 1;
    }

    if(dc->num_vm_types >= MAX_VM_TYPES){
        pthread_mutex_unlock(&dc->lock);
        fprintf(stderr, "Maximum of VM types reached.\n");
        return 1;
    }

    dc->vm_types[dc->num_vm_types++] = *type;

    pthread_mutex_unlock(&dc->lock);

    return 0;
}

int datacenter_reserve(DataCenter *dc, Reservation *reservation) {
    if(reservation_validate(dc, reservation)) {
        return 1;
    }

    while(1) {
        switch(reservation_try_apply(dc, reservation)) {
            case DC_RESERVE_OK: // success
                return 0;

            case DC_RESERVE_ERROR: // failure, don't try again
                return 1;

            case DC_RESERVE_RETRY: // temporary lack of resources

                fprintf(stderr, "No enough current capacity. Waiting...\n");
                // Wait for 1 second before trying again 
                //(could be improved with a condition variable to avoid busy waiting)
                sleep(1); 
                continue;

            default:
                return 1;
        }
    }  
}

int datacenter_reserve_for_client(DataCenter *dc, Reservation *request, unsigned int client_id, pid_t client_pid) {

    if (dc == NULL || request == NULL || client_pid <= 0 || client_id > INT_MAX ||
        request->items_count == 0 || request->items_count > MAX_RESERVATIONS_ITEMS ||
        request->id[0] == '\0' || memchr(request->id, '\0', sizeof(request->id)) == NULL) {
      return DC_RESERVE_ERROR;
    }

    Reservation reservation = {0};
    memcpy(reservation.id, request->id, sizeof(reservation.id));
    reservation.items_count = request->items_count;
    reservation.timeout_seconds = request->timeout_seconds;
    reservation.owner_client_id = client_id;
    reservation.owner_pid = client_pid;
    reservation.owner_connected = 1;

    for (size_t i = 0; i < request->items_count; i++) {
        const ReservationItem *item = &request->items[i];

        if (item->vm_type_id[0] == '\0' || memchr(item->vm_type_id, '\0', sizeof(item->vm_type_id)) == NULL) {
            return DC_RESERVE_ERROR;
        }

        memcpy(reservation.items[i].vm_type_id, item->vm_type_id, sizeof(reservation.items[i].vm_type_id));
        reservation.items[i].amount = item->amount;
        reservation.items[i].server_id = item->server_id;
    }

    return reservation_try_apply(dc, &reservation);
}

// Caller holds dc->lock.
static void release_pending_vm(VM *vm) {
    Server *server = vm->server;

    for (size_t i = 0; i < server->num_hosted_vms; i++) {
        if (server->hosted_vms[i] == vm) {
            resources_add(&server->available, vm->type->required);
            memmove(&server->hosted_vms[i], &server->hosted_vms[i + 1],
                    (server->num_hosted_vms - i - 1) * sizeof(VM *));
            server->num_hosted_vms--;
            server->hosted_vms[server->num_hosted_vms] = NULL;
            break;
        }
    }
    free(vm);
}

void datacenter_disconnect_client(DataCenter *dc, unsigned int client_id) {
    if (dc == NULL){
        return;
    }

    pthread_mutex_lock(&dc->lock);

    for (size_t i = 0; i < dc->num_reservations; i++) {
        if (dc->reservations[i].owner_client_id == client_id)
            dc->reservations[i].owner_connected = 0;
    }

    size_t i = 0;
    while (i < dc->num_reservations) {
        Reservation *reservation = &dc->reservations[i];
        if (reservation->owner_client_id != client_id ||
            reservation->state != RES_STATE_PENDING) {
            i++;
            continue;
        }

        for (size_t j = 0; j < reservation->num_vms; j++) {
            if (reservation->vms[j] != NULL) {
                release_pending_vm(reservation->vms[j]);
                reservation->vms[j] = NULL;
            }
        }

        memmove(&dc->reservations[i], &dc->reservations[i + 1], (dc->num_reservations - i - 1) * sizeof(Reservation));
        dc->num_reservations--;
        memset(&dc->reservations[dc->num_reservations], 0, sizeof(Reservation));
        
    }

    pthread_mutex_unlock(&dc->lock);
}

/* Caller holds dc->lock. Keep only the VMs actually launched after failure. */
static void handle_partial_execution(Reservation *res) {
    if (res->running_vms == 0) {
        res->start_time = (struct timespec){0};
        res->timeout_stage = 0;
        return;
    }

    size_t kept = 0;
    size_t original_count = res->num_vms;
    for (size_t i = 0; i < original_count; i++) {
        VM *vm = res->vms[i];
        if (vm->state == VM_STATE_RUNNING){
          res->vms[kept++] = vm;
        }
        else{
          release_pending_vm(vm);
        }
    }
    for (size_t i = kept; i < original_count; i++){
        res->vms[i] = NULL;
    }
    res->num_vms = kept;
    res->state = RES_STATE_RUNNING;
}


int datacenter_execute(DataCenter *dc, const char *reservation_id) {
    return datacenter_execute_for_client(dc, reservation_id, 0);
}

int datacenter_execute_for_client(DataCenter *dc, const char *reservation_id, unsigned int client_id) {
    if (dc == NULL || reservation_id == NULL || reservation_id[0] == '\0' ||
        strnlen(reservation_id, MAX_STRING_SIZE) == MAX_STRING_SIZE) {
        return 1;
    }

    pthread_mutex_lock(&dc->lock);
    Reservation *res = find_pending_reservation(dc, client_id, reservation_id);

    if (!res || res->num_vms == 0) {
        pthread_mutex_unlock(&dc->lock);
        return 1;
    }

    if (clock_gettime(CLOCK_MONOTONIC, &res->start_time) != 0) {
        pthread_mutex_unlock(&dc->lock);
        return 1;
    }
    res->timeout_stage = 1;

    res->running_vms = 0;
    if (spawn_all_vms(dc, res) != 0) {
        handle_partial_execution(res);
        pthread_mutex_unlock(&dc->lock);
        return 1;
    }

    res->state = RES_STATE_RUNNING;

    pthread_mutex_unlock(&dc->lock);

    return 0;
}

int datacenter_snapshot_vms(DataCenter *dc, VMListEntry **entries, size_t *count) {
    if (entries != NULL){
      *entries = NULL;
    }
    if (count != NULL){
      *count = 0;
    }
    if (dc == NULL || entries == NULL || count == NULL){
      return 1;
    }

    if (pthread_mutex_lock(&dc->lock) != 0){
      return 1;
    }

    size_t total = 0;
    for (size_t i = 0; i < dc->num_servers; i++) {
        if (dc->servers[i].num_hosted_vms > SIZE_MAX - total) {
            pthread_mutex_unlock(&dc->lock);
            return 1;
        }
        total += dc->servers[i].num_hosted_vms;
    }

    if (total == 0) {
        pthread_mutex_unlock(&dc->lock);
        return 0;
    }

    if (total > SIZE_MAX / sizeof(VMListEntry)) {
        pthread_mutex_unlock(&dc->lock);
        return 1;
    }

    VMListEntry *snapshot = calloc(total, sizeof(*snapshot));
    if (snapshot == NULL) {
        pthread_mutex_unlock(&dc->lock);
        return 1;
    }

    size_t index = 0;
    for (size_t i = 0; i < dc->num_servers; i++) {
        Server *server = &dc->servers[i];
        for (size_t j = 0; j < server->num_hosted_vms; j++) {
            VM *vm = server->hosted_vms[j];
            VMListEntry *entry = &snapshot[index++];

            memcpy(entry->vm_id, vm->id, sizeof(entry->vm_id));
            entry->vm_id[sizeof(entry->vm_id) - 1] = '\0';

            memcpy(entry->vm_type_id, vm->type->id, sizeof(entry->vm_type_id));
            entry->vm_type_id[sizeof(entry->vm_type_id) - 1] = '\0';
            
            entry->client_id = vm->client_id;
            entry->server_id = server->id;
            entry->vm_state = (char)vm->state;
        }
    }

    pthread_mutex_unlock(&dc->lock);
    *entries = snapshot;
    *count = total;
    return 0;
}

int datacenter_list(DataCenter *dc) {
  pthread_mutex_lock(&dc->lock);

  pthread_mutex_lock(&print_lock);

  printf("=================================== DATA CENTER STATUS ===================================\n");
  printf("\n[ PHYSICAL SERVERS ] (%zu total)\n", dc->num_servers);
  printf("------------------------------------------------------------------------------------------\n");

  for (size_t i = 0; i < dc->num_servers; i++) {
    Server *server = &dc->servers[i];

    Resources used = server->total;
    resources_sub(&used, server->available);

    printf(" Server #%zu\n", server->id);
    printf("   ├─ Resources Total     : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            server->total.cpu, server->total.ram, server->total.disk);
    printf("   ├─ Resources Used      : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            used.cpu, used.ram, used.disk);
    printf("   ├─ Resources Available : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            server->available.cpu, server->available.ram, server->available.disk);
    printf("   └─ Hosted VMs (%zu):\n", server->num_hosted_vms);

    if (server->num_hosted_vms == 0) {
      printf("        (None)\n");
    } else {
      for (size_t j = 0; j < server->num_hosted_vms; j++) {
        VM *vm = server->hosted_vms[j];
        const char *prefix = (j == server->num_hosted_vms - 1) ? "└──" : "├──";

        printf("        %s VM ID : %-16s | Type: %-10s | State: %-10s",
                prefix,
                vm->id,
                vm->type ? vm->type->id : "Unknown",
                vm_state_to_string(vm->state));

        if (vm->state == VM_STATE_RUNNING) {
          printf(" | PID: %d", (int)vm->pid);
        }
        printf("\n");
      }
    }
    printf("\n");
  }

  printf("[ DEFINED VM TYPES ] (%zu registered)\n", dc->num_vm_types);
  printf("------------------------------------------------------------------------------------------\n");
  if (dc->num_vm_types == 0) {
    printf(" (None)\n\n");
  } else {
      for (size_t i = 0; i < dc->num_vm_types; i++) {
        VMType vt = dc->vm_types[i];
        printf("  * Type ID: %-12s | Requirements: %.2f vCPU, %zu GB RAM, %zu GB Disk\n",
                vt.id, vt.required.cpu, vt.required.ram, vt.required.disk);
        printf("    ├─ Executable : %s\n", vt.exec_path);
        printf("    └─ Input Dir  : %s\n\n", vt.input_folder);
      }
      printf("\n");
  }

  printf("[ RESERVATIONS ] (%zu total)\n", dc->num_reservations);
  printf("------------------------------------------------------------------------------------------\n");
  if (dc->num_reservations == 0) {
    printf(" (None)\n\n");
  } else {
    for (size_t i = 0; i < dc->num_reservations; i++) {
      Reservation res = dc->reservations[i];
      printf("  * Reservation ID: %-12s | State: %-8s | Total VMs: %zu\n",
              res.id, res_state_to_string(res.state), res.num_vms);

      printf("    ├─ Requested Pairs:\n");
      for (size_t k = 0; k < res.items_count; k++) {
        printf("    │    • %-12s : %zu unit(s)\n", res.items[k].vm_type_id, res.items[k].amount);
      }

      printf("    └─ Allocated VMs:\n");
      if (res.num_vms == 0) {
        printf("         (None)\n");
      } else {
          for (size_t k = 0; k < res.num_vms; k++) {
            VM *vm = res.vms[k];
            const char *prefix = (k == res.num_vms - 1) ? "└──" : "├──";
            printf("         %s ID: %-15s | Host Server: #%zu\n",
                    prefix,
                    vm->id,
                    vm->server->id);
          }
      }
      printf("\n");
    }
  }

  printf("================================================================--------------------------\n\n");
  
  fflush(stdout);
  pthread_mutex_unlock(&print_lock);

  pthread_mutex_unlock(&dc->lock);

  return 0;
}

void datacenter_wait(unsigned int delay_ms){
  struct timespec delay = (struct timespec){delay_ms / 1000, (delay_ms % 1000) * 1000000};
  nanosleep(&delay, NULL);
}
