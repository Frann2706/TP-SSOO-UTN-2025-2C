#include <threads_master.h>
#include <externthreads.h>
#include "Planificadores.h"
#include <externplani.h>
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

extern t_list*       g_workers;         // lista de (t_worker*)
extern t_list*      g_ready;      // lista READY para ambos algoritmos
extern t_dictionary* g_exec_by_worker;  // key "<sock>", val (t_qc_query*)

extern char* algoritmo;
extern t_log* logger;

extern pthread_mutex_t mutex_workers;
extern pthread_mutex_t mutex_qc_inbox;
extern sem_t sem_worker_libre;
extern sem_t sem_query_ready;

void* planificador(void* args) {
    while (1) {
        if (strcmp(algoritmo, "FIFO") == 0) {
            // Para FIFO esperamos que exista READY y que haya Worker libre.
            sem_wait(&sem_query_ready);
            sem_wait(&sem_worker_libre);
            intentar_despachar(logger); // tu FIFO actual
        } else if (strcmp(algoritmo, "PRIORIDADES") == 0) {
            // Un “tick” cada vez que cambia algo (llega query, fin, desalojada, aging)
            sem_wait(&sem_query_ready);
            intentar_despachar_prioridades(logger);
        
    }
    
}
        return NULL;
}







