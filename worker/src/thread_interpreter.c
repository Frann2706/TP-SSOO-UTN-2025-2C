#include "thread_interpreter.h"
#include <worker.h>
#include <thread_listener.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <semaphore.h>
#include <commons/string.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>


extern t_log* logger;

extern sem_t sem_execute;

extern pthread_mutex_t mutex_query;

extern t_query query;

void* thread_interpreter(void* arg){
    while (1){
        sem_wait(&sem_execute);

        // Copiamos los datos de la query de forma atómica
        pthread_mutex_lock(&mutex_query);
        int   qid  = query.qid;
        char* path = strdup(query.path_query); // copio para evitar cambios concurrentes
        int   pc_inicial = query.pc;
        pthread_mutex_unlock(&mutex_query);

        t_query_data* my_query = query_data_cargar_o_guardar(qid, path, logger);
        if (!my_query || !my_query->instrucciones) {
            log_error(logger, "No pude preparar Query %d (%s)", qid, path);
            free(path);
            continue;
        }

        int total = list_size(my_query->instrucciones);
        if (pc_inicial >= total) {
            log_warning(logger, "PC %d fuera de rango (total=%d). Aviso fin.", pc_inicial, total);
            //avisar_fin_a_master(qid);
            free(path);
            continue;
        }

        int error = 0;

        while (pc_inicial < total){

            /*
            if (desalojo){
              code  
            }  
            */

            char* linea = list_get(my_query->instrucciones, pc_inicial);

            ejecutar_instruccion(qid, linea, logger);

            //falta hacer como 5 cositas de chequear desalojo

            pc_inicial++;

        }

    }
}