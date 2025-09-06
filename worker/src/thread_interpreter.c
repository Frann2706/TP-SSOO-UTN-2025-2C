#include "thread_interpreter.h"
#include <worker.h>
#include <thread_listener.h>
#include <pthread.h>
#include <commons/log.h>
#include <semaphore.h>
#include <commons/log.h>

extern t_log* logger;

extern sem_t sem_execute;

extern pthread_mutex_t mutex_query;

extern t_query query;

void* thread_interpreter(void* arg){

    while (1){
        sem_wait(&sem_execute);

        pthread_mutex_lock(&mutex_query);

        int qid = query.qid;
        char* path = query.path_query;
        int pc = query.pc;

        FILE* archivo_pseudocodigo = fopen(path, "r");

        if(!archivo_pseudocodigo){
            log_error(logger, "No se pudo abrir el archivo %s", path);

            break;
        }







        
    }
}