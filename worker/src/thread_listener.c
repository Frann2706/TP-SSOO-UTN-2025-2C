#include "thread_listener.h"
#include <op_code.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <stdlib.h>
#include <protocolo.h>
#include <worker.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>

//Variables globales del MAIN
extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
extern bool laburo;
extern int tam_memoria;
extern int retardo_memoria;
extern char* algoritmo;
extern char* path_queries;

t_query query;

sem_t sem_execute;

bool flag_desalojo_atomico = false;

extern pthread_mutex_t mutex_query;

void* master_escuchar(void* args){

    while (1){
    
        int cod_op = recibir_operacion(socket_master, logger);

        switch (cod_op){

            case EJECUTAR_QUERY:{
                log_info(logger, "A laburar papi");

                query = recibir_query(socket_master);

                char path_query[256];
                sprintf(path_query, "%s%s", path_queries, query.path_query);
                
                query.path_query = strdup(path_query);

                log_info(logger, "## Query %d: Se recibe la Query. El path de operaciones es: %s", query.qid , path_query);

                sem_post(&sem_execute);
                
                break;
            }

            case DESALOJO:{                
                log_info(logger, "desalojandin ando");
                
                flag_desalojo_atomico = true;

                break;
            }

            case DESALOJO_EXIT:{
                log_info(logger, "desalojandin finiquitandin");

                flag_desalojo_atomico = true;

                break;
            }

            default:{
                break;
            }
        }
    }
}

