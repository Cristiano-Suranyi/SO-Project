#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "parser.h"
#include "datacenter.h"
#include "constants.h"

#include <fcntl.h>
#include <pthread.h>
#include "threads.h"




int main(int argc, char **argv){
	DataCenter dc;
	datacenter_init(&dc);

	if (argc <6) {
    fprintf(stderr, "Usage: %s <servers> <ram> <disk> <cpus> <input_dir> [<max_threads>]\n", argv[0]);
    return 1;
  }

	size_t servers;
	size_t ram;
	size_t disk;
	double cpu;
	size_t max_threads = 1;
	char *input_dir = NULL;

	if (parse_size_t_arg(argv[1], &servers) != 0 ||
			parse_size_t_arg(argv[2], &ram) != 0 ||
			parse_size_t_arg(argv[3], &disk) != 0 ||
			parse_double_arg(argv[4], &cpu) != 0){
		fprintf(stderr, "Invalid command line arguments.\n");
		return 1;
	}

	// A partir do argv[5], procuramos qual é a diretoria e qual é o MAX_THREADS
	for (int i = 5; i < argc; i++) {
        if (path_exists(argv[i])) {
            input_dir = argv[i];
        } 
		else {
            size_t temp;
            if (parse_size_t_arg(argv[i], &temp) == 0) {
                if (i == argc - 1 && temp > 0) {
                    max_threads = temp;
                }
            }
        }
    }

    if (input_dir == NULL) {
        fprintf(stderr, "Invalid input directory.\n");
        return 1;
    }

	Resources resources = {
    .ram = ram,
    .disk = disk,
    .cpu = cpu
	};

	if (datacenter_configure(&dc, servers, &resources) != 0) {
		fprintf(stderr, "Failed to configure Data Center.\n");
		return 1;
	}

	char **conf_files = NULL;
	int num_files = listFiles(input_dir, ".conf", &conf_files);

	if (num_files < 0) {
		fprintf(stderr, "Failed to list configuration files.\n");
		datacenter_destroy(&dc);
		return 1;
	}

	dc.max_threads = max_threads;
	
	if (num_files > 0) {
        threads_pool_start_and_wait(&dc, conf_files, num_files, max_threads);
    }

	for (int i = 0; i < num_files; i++) {
        free(conf_files[i]);
	}
    free(conf_files);
		
	datacenter_wait_for_running_vms(&dc);
	datacenter_destroy(&dc);

	return 0;
}