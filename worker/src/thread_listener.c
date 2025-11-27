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
#include <signal.h>

//Variables globales del MAIN
extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
extern int tam_memoria;
extern int retardo_memoria;
extern char* algoritmo;
extern char* path_queries;

t_query query;

extern sem_t sem_execute;

volatile sig_atomic_t flag_desalojo_atomico = 0;

extern pthread_mutex_t mutex_query;

void* master_escuchar(void* args){

    while (1){
        log_info(logger, "Esperandin");
        
        int cod_op = recibir_operacion(socket_master, logger);

        switch (cod_op){

            case EJECUTAR_QUERY: {
                log_info(logger, "A laburar papi");

                // Resetear flag de desalojo al arrancar una query nueva
                flag_desalojo_atomico = 0;

                query = recibir_query(socket_master);

                // Armar path absoluto de forma segura
                size_t need = strlen(path_queries) + strlen(query.path_query) + 1;
                char* path_abs = malloc(need);
                snprintf(path_abs, need, "%s%s", path_queries, query.path_query);

                // Reemplazar el path (liberando el viejo para evitar leak)
                free(query.path_query);
                query.path_query = path_abs;

                //a chequear todo esto igual te digo 

                log_info(logger, "## Query <%d>: Se recibe la Query. El path de operaciones es: <%s>", query.qid, query.path_query);

                sem_post(&sem_execute);
                break;
            }

            case DESALOJO:{                
                log_info(logger, "desalojandin ando");
                
                flag_desalojo_atomico = 1;

                break;
            }

            case DESALOJO_EXIT:{
                log_info(logger, "desalojandin finiquitandin");

                flag_desalojo_atomico = 1;

                break;
            }

            case -1:{
                log_info(logger, "error se desconecto el master puede ser?");
                exit(EXIT_FAILURE);
            }

            default:{
                break;
            }
        }
    }
}

