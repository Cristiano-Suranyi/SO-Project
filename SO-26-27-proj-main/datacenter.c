#include "datacenter.h"
#include "datacenter_utils.h"

#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <errno.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <limits.h>

void datacenter_init(DataCenter *dc) {
  dc->servers = NULL;
  dc->num_servers = 0;

  dc->num_vm_types = 0;

  dc->num_reservations = 0;

  dc->configured = 0;
}

void datacenter_destroy(DataCenter *dc) {
  for (size_t i = 0; i < dc->num_servers; i++) {
    for(size_t j = 0; j < dc->servers[i].num_hosted_vms; j++){
      free(dc->servers[i].hosted_vms[j]);
    }
  }
  free(dc->servers);
}

int datacenter_configure(DataCenter *dc, size_t num_servers, Resources *resources){
  if(dc->configured){
    fprintf(stderr, "Data Center is already configured!\n");
    return 1;
  }

  if (num_servers == 0 || resources->ram == 0 || resources->disk == 0 || resources->cpu <= 0.0) {
    fprintf(stderr, "Invalid configuration values.\n");
    return 1;
  }

  dc->servers = (Server*)malloc(num_servers*sizeof(Server));

  if(dc->servers == NULL){
    fprintf(stderr, "Failed to allocate memory for servers.\n");
    return 1;
  }

  for (size_t i = 0; i < num_servers; i++) {
    dc->servers[i].id = i+1;
    dc->servers[i].total = *resources;
    dc->servers[i].available = *resources;
    dc->servers[i].num_hosted_vms = 0;
  }

  dc->num_servers = num_servers;
  dc->configured = 1;

  return 0;
}

int datacenter_define_VM(DataCenter *dc, VMType *type){
  if (!dc->configured) {
    fprintf(stderr, "Data Center needs to be configured!\n");
    return 1;
  }

  if(VMType_exists(dc, type->id) != NULL){
    fprintf(stderr, "VM type with id %s already exists.\n", type->id);
    return 1;
  }

  char abs_exec_path[PATH_MAX];
    if (absolute_path(type->exec_path, abs_exec_path, sizeof(abs_exec_path)) != 0) {
        fprintf(stderr, "Invalid executable path (cannot resolve absolute path).\n");
        return 1;
    }
    // Substitui o caminho relativo lido pelo caminho absoluto no tipo de VM
    strncpy(type->exec_path, abs_exec_path, MAX_PATH_SIZE - 1);
    type->exec_path[MAX_PATH_SIZE - 1] = '\0';

  if (!path_exists(type->input_folder)) {
    fprintf(stderr, "Invalid input folder.\n");
    return 1;
  }

  if(dc->num_vm_types >= MAX_VM_TYPES){
    fprintf(stderr, "Maximum of VM types reached.\n");
    return 1;
  }
  
  // Evita overflow na conversão GB -> bytes.
  rlim_t max_gb = ((rlim_t)-1) >> 30;
  if (type->required.ram > max_gb || type->required.disk > max_gb) {
    fprintf(stderr, "VM resources too large.\n");
    return 1;
  }

  type->ram_bytes  = (rlim_t)type->required.ram  << 30;
  type->disk_bytes = (rlim_t)type->required.disk << 30;
  
  double total_cpus =
    dc->servers[0].total.cpu * (double)dc->num_servers;

  if (total_cpus <= 0.0) {
      fprintf(stderr, "Invalid total CPU capacity.\n");
      return 1;
  }

  type->cpulimit =
      (type->required.cpu / total_cpus) * 100.0;

  dc->vm_types[dc->num_vm_types++] = *type;

  return 0;
}

int datacenter_reserve(DataCenter *dc, Reservation *reservation) {
  if (!dc->configured) {
    fprintf(stderr, "Data Center needs to be configured!\n");
    return 1;
  }

  if(reservation_validate(dc, reservation) != 0){
    return 1;
  }

  if (dc->num_reservations >= MAX_RESERVATIONS){
    fprintf(stderr, "Max number of reservations reached\n");
    return 1;
  }

  if (reservation_commit(dc, reservation) != 0)
    return 1;

  dc->reservations[dc->num_reservations] = *reservation;
  dc->num_reservations++;

  return 0;
}


/*
 * Reaps all child processes that have already terminated.
 * WNOHANG ensures that this function does not block.
 */
void datacenter_reap_finished_vms(DataCenter *dc) {
    for (;;) {
        int status;
        pid_t pid = waitpid(-1, &status, WNOHANG);

        if (pid > 0) {
            handle_finished_vm(dc, pid, status);
        } else if (pid == 0) {
            return;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == ECHILD) {
            return;
        } else {
            perror("waitpid");
            return;
        }
    }
}


/*
 * Waits for running VM processes before the main program exits.
 */
void datacenter_wait_for_running_vms(DataCenter *dc) {
    for (size_t i = dc->num_reservations; i-- > 0; ) {
        if (dc->reservations[i].state == RES_STATE_RUNNING) {
            wait_for_all_vms(dc, &dc->reservations[i]);
        }
    }
}
/*
 * Creates a directory if it does not already exist.
 */
static int ensure_directory_exists(const char *path) {
    if (mkdir(path, 0755) == 0) {
        return 0;
    }

    int saved_errno = errno;

    if (saved_errno == EEXIST && path_exists(path)) {
        return 0;
    }

    fprintf(stderr,
            "Cannot create directory '%s': %s\n",
            path,
            strerror(saved_errno));

    return 1;
}

/*
 * Creates the directory structure required by one VM.
 */
static int prepare_vm_directory(
    const Reservation *reservation,
    const VM *vm,
    char *destination,
    size_t destination_size
) {
    if (ensure_directory_exists("/tmp/CloudIST") != 0) {
        return 1;
    }

    char reservation_dir[MAX_PATH_SIZE];

    int length = snprintf(
        reservation_dir,
        sizeof(reservation_dir),
        "/tmp/CloudIST/%s",
        reservation->id
    );

    if (length < 0 || (size_t)length >= sizeof(reservation_dir)) {
        fprintf(stderr, "Reservation directory path is too long.\n");
        return 1;
    }

    if (ensure_directory_exists(reservation_dir) != 0) {
        return 1;
    }

    length = snprintf(
        destination,
        destination_size,
        "%s/%s",
        reservation_dir,
        vm->id
    );

    if (length < 0 || (size_t)length >= destination_size) {
        fprintf(stderr, "VM directory path is too long.\n");
        return 1;
    }

    return ensure_directory_exists(destination);
}

int datacenter_execute(DataCenter *dc, const char *reservation_id) {
    if (!dc->configured) {
        fprintf(stderr, "Data Center needs to be configured!\n");
        return 1;
    }

    Reservation *res = find_pending_reservation(dc, reservation_id);

    if (res == NULL) {
        return 1;
    }

    /*
     * Prepare the input directory of every VM before starting any process.
     */
    for (size_t i = 0; i < res->num_vms; i++) {
      VM *vm = res->vms[i];

      char destination[MAX_PATH_SIZE];

      if (prepare_vm_directory(
              res,
              vm,
              destination,
              sizeof(destination)) != 0) {
          fprintf(stderr,
                  "Failed to prepare directory for VM %s.\n",
                  vm->id);
          return 1;
      }

      if (copy_directory_contents(
              vm->type->input_folder,
              destination) != 0) {
          fprintf(stderr,
                  "Failed to copy input files for VM %s.\n",
                  vm->id);
          return 1;
      }
    }

    /*
     * Start the VMs. The function returns after forking the processes.
     */
    if (spawn_all_vms(res) != 0) {
        return 1;
    }

    res->state = RES_STATE_RUNNING;

    /*
     * Do not wait here. The main loop will monitor the VM processes.
     */
    return 0;
}

int datacenter_list(DataCenter *dc) {
  if (!dc->configured) {
    fprintf(stderr, "Data Center needs to be configured!\n");
    return 1;
  }

  printf("=================================== DATA CENTER STATUS ===================================\n");
  printf("\n[ PHYSICAL SERVERS ] (%zu total)\n", dc->num_servers);
  printf("------------------------------------------------------------------------------------------\n");

  for (size_t i = 0; i < dc->num_servers; i++) {
    Server server = dc->servers[i];

    Resources used = server.total;
    resources_sub(&used, server.available);

    printf(" Server #%zu\n", server.id);
    printf("   ├─ Resources Total     : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            server.total.cpu, server.total.ram, server.total.disk);
    printf("   ├─ Resources Used      : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            used.cpu, used.ram, used.disk);
    printf("   ├─ Resources Available : %6.2f vCPUs | %3zu GB RAM | %3zu GB Disk\n",
            server.available.cpu, server.available.ram, server.available.disk);
    printf("   └─ Hosted VMs (%zu):\n", server.num_hosted_vms);

    if (server.num_hosted_vms == 0) {
      printf("        (None)\n");
    } else {
      for (size_t j = 0; j < server.num_hosted_vms; j++) {
        VM *vm = server.hosted_vms[j];
        const char *prefix = (j == server.num_hosted_vms - 1) ? "└──" : "├──";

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
  return 0;
}

void datacenter_wait(unsigned int delay_ms){
  struct timespec delay = (struct timespec){delay_ms / 1000, (delay_ms % 1000) * 1000000};
  nanosleep(&delay, NULL);
}