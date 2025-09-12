#include "threads_master.h"
#include "externthreads.h"
#include <Planificadores.h>
#include "externplani.h"
#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>
#include <commons/collections/list.h>
#include <commons/collections/queue.h>
#include <commons/collections/dictionary.h>
#include <commons/log.h>
#include <semaphore.h>
#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

extern t_log*        logger;

extern t_list*       g_workers;         // lista de (t_worker*)
extern t_queue*      g_ready_fifo;      // cola READY
extern t_dictionary* g_exec_by_worker;  // key "<sock>", val (t_qc_query*)

extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_qc_inbox;
sem_t sem_worker_libre;
sem_t sem_query_ready;

void iniciar_planificador(){
    g_ready_fifo = queue_create();

    sem_init(&sem_worker_libre, 0, 0);
    sem_init(&sem_query_ready, 0, 0);

    pthread_t hilo_pl;

    pthread_create(&hilo_pl, NULL, planificador, NULL);
    pthread_detach(hilo_pl);
}