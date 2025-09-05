#include "thread_listener.h"
#include <op_code.h>
#include <commons/log.h>
#include <stdlib.h>
#include <protocolo.h>
#include <worker.h>
#include <pthread.h>
#include <semaphore.h>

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



pthread_mutex_t mutex_query = PTHREAD_MUTEX_INITIALIZER;

void* master_escuchar(void* args){
    
    while (1){
    
        int cod_op = recibir_operacion(socket_master, logger);

        switch (cod_op){

            case EJECUTAR_QUERY:{
                log_info(logger, "A laburar papi");
                
                //RECIBIMOS LOS DATOS ACA
                char* path;
                query_id;
                pc;


                // LO CAMBIAMOS ACA
                char path_query[256];
                sprintf(path_query, "%s%s", path_queries,path);

                log_info(logger, "## Query %d: Se recibe la Query. El path de operaciones es: %s", query_id, path_query);

                laburo = true;
                
                break;
            }

            case DESALOJO:{

                log_info(logger, "desalojandin ando");

                break;
            }

            case DESALOJO_EXIT:{

                log_info(logger, "desalojandin finiquitandin");

                break;
            }

            default:{
                break;
            }
        }
    }
}

