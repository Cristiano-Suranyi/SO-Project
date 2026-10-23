
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>

#include "threads.h"
#include "parser.h"
#include "datacenter.h"
#include "constants.h"


void work_queue_init(WorkQueue *queue, DataCenter *dc, char **files, int num_files) {
    queue->dc = dc;
    queue->files = files;
    queue->num_files = num_files;
    queue->current_index = 0;
    pthread_mutex_init(&queue->lock, NULL);
}

void work_queue_destroy(WorkQueue *queue) {
    pthread_mutex_destroy(&queue->lock);
}

void *thread_for_each_file(void *arg_queue){
	WorkQueue *queue = (WorkQueue *)arg_queue;

	while(1){
		char *file_path = NULL;

		pthread_mutex_lock(&queue->lock);
		if (queue->current_index < queue->num_files) {
            file_path = queue->files[queue->current_index++];
        }
        pthread_mutex_unlock(&queue->lock);

		if (file_path == NULL) {
            break;
        }

		int fd = open(file_path, O_RDONLY);

		if (fd == -1) {
			fprintf(stderr, "Error opening conf file: %s\n", file_path);
			continue;
		}

		int done = 0;

		while (!done) {

			datacenter_reap_finished_vms(queue->dc);

			switch (get_next_command(fd)) {
				case CMD_DEFINE: {
					VMType vmtype;

					if (parse_define(fd, &vmtype) != 0) {
						fprintf(stderr, "Invalid define command. See H (help) for usage.\n");
						continue;
					}

					if(datacenter_define_VM(queue->dc, &vmtype) != 0){
						fprintf(stderr, "Failed to define VM.\n");
						continue;
					}

					printf("VM successfully defined!\n");

					break;
				}

				case CMD_RESERVE: {
					Reservation reservation = {0};

					size_t num_items = parse_reserve(fd, &reservation, MAX_RESERVATIONS_ITEMS);

					if (num_items == 0) {
						fprintf(stderr, "Invalid reserve command. See H (help) for usage.\n");
						continue;
					}

					if (datacenter_reserve(queue->dc, &reservation) != 0) {
						fprintf(stderr, "Failed to reserve VMs.\n");
						continue;
					}

					printf("Reservation made successfully!\n");

					break;
				}

				case CMD_EXECUTE: {
					char id[MAX_STRING_SIZE];

					if(parse_execute(fd, id) != 0){
						fprintf(stderr, "Invalid execute command. See H (help) for usage.\n");
						continue;
					}

					if (datacenter_execute(queue->dc, id) != 0) {
						fprintf(stderr, "Failed to execute reservation.\n");
						continue;
					}

					printf("Finished reservation execution!\n");

					break;
				}

				case CMD_LIST: {
					if (datacenter_list(queue->dc) != 0) {
						fprintf(stderr, "Failed to list VMs.\n");
						continue;
					}

					break;
				}

				case CMD_WAIT: {
					unsigned int delay;

					if(parse_wait(fd, &delay) != 0){
						fprintf(stderr, "Invalid wait command. See H (help) for usage.\n");
						continue;
					}

					unsigned int remaining = delay;

					while (remaining > 0) {
						unsigned int step = remaining < 10U ? remaining : 10U;

						datacenter_wait(step);
						datacenter_reap_finished_vms(queue->dc);

						remaining -= step;
					}
					break;
				}

				case CMD_INVALID: {
					fprintf(stderr, "Invalid Command. See H (help) for usage.\n");
					break;
				}

				case CMD_HELP: {
					printf(
						"Spaces between arguments are allowed, but not after command end.\n"
						"Available commands:\n"
						" D <VM_TYPE_ID> <INPUT_FOLDER> <EXECUTABLE_PATH> <RAM_NEEDED> <DISK_NEEDED> <VCPU_NEEDED_COUNT>\n"
						" R <RESERVATION_ID> [<VM_TYPE_ID> <COUNT> <SERVER_ID>]+\n"
						" A <RESERVATION_ID>\n"
						" L\n"
						" E <DELAY_MS>\n"
						" H\n"
					);
					break;
				}

				case CMD_EMPTY: {
					break;
				}

				case EOC: {
					done = 1;
					break;
				}
			}
		}
		close(fd);
	}
    return NULL;
}



int threads_pool_start_and_wait(DataCenter *dc, char **conf_files, int num_files, size_t max_threads) {
    if (num_files <= 0) {
        return 0;
    }

    if (max_threads == 0) {
        return 1;
    }

    size_t actual_threads = max_threads;

    if (actual_threads > (size_t)num_files) {
        actual_threads = (size_t)num_files;
    }

    WorkQueue queue;
    work_queue_init(&queue, dc, conf_files, num_files);

    pthread_t *threads = malloc(actual_threads * sizeof(pthread_t));

    if (threads == NULL) {
        fprintf(stderr, "Failed to allocate worker threads.\n");
        work_queue_destroy(&queue);
        return 1;
    }

    size_t created = 0;
    int result = 0;

    for (size_t i = 0; i < actual_threads; i++) {
        if (pthread_create(&threads[i], NULL, thread_for_each_file, &queue) != 0) {
            fprintf(stderr, "Failed to create worker thread.\n");
            result = 1;
            break;
        }

        created++;
    }

    for (size_t i = 0; i < created; i++) {
        if (pthread_join(threads[i], NULL) != 0) {
            fprintf(stderr, "Failed to join worker thread.\n");
            result = 1;
        }
    }

    free(threads);
    work_queue_destroy(&queue);

    return result;
}
