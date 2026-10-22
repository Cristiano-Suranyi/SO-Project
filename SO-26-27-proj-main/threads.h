#ifndef THREADS_H
#define THREADS_H

#include <pthread.h>
#include <stddef.h>
#include "datacenter.h"


typedef struct {
    DataCenter *dc;         // Ponteiro para o DataCenter
    char **files;           // Array com os caminhos dos ficheiros .conf
    int num_files;          // Número total de ficheiros
    int current_index;      // Ficheiro atual a ser retirado pela thread
    pthread_mutex_t lock;   // Mutex de proteção da fila
} WorkQueue;


/**
 * Inicializa a Fila de Trabalho (WorkQueue).
 */
void work_queue_init(WorkQueue *queue, DataCenter *dc, char **files, int num_files);

/**
 * Destrói a Fila de Trabalho e liberta os seus trincos.
 */
void work_queue_destroy(WorkQueue *queue);

/**
 * Função executada por cada Worker Thread para processar ficheiros .conf em paralelo.
 *
 * @param arg_queue Ponteiro para a estrutura WorkQueue.
 * @return NULL no término da thread.
 */
void *thread_for_each_file(void *arg_queue);

/**
 * Cria e lança o Pool de Worker Threads, aguardando que todas concluam o processamento.
 *
 * @param dc Ponteiro para o DataCenter.
 * @param conf_files Array com os nomes dos ficheiros .conf.
 * @param num_files Número total de ficheiros.
 * @param max_threads Número máximo de worker threads a criar.
 * @return 0 em caso de sucesso, 1 em caso de erro.
 */
int threads_pool_start_and_wait(DataCenter *dc, char **conf_files, int num_files, size_t max_threads);

#endif