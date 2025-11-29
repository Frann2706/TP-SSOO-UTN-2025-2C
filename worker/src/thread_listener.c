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

                flag_desalojo_atomico = 0;

                // 1) Recibimos la query en una variable local
                t_query nueva = recibir_query(socket_master);

                // 2) Armamos el path absoluto en base a esa local
                size_t need = strlen(path_queries) + strlen(nueva.path_query) + 1;
                char* path_abs = malloc(need);
                snprintf(path_abs, need, "%s%s", path_queries, nueva.path_query);
                free(nueva.path_query);
                nueva.path_query = path_abs;

                // 3) Ahora sí, escribimos el global BAJO MUTEX
                pthread_mutex_lock(&mutex_query);

                // si querés, por prolijidad, liberar el viejo path_query global:
                if (query.path_query) {
                    free(query.path_query);
                }

                query = nueva;  // copia por valor: qid, pc, path_query (puntero)

                pthread_mutex_unlock(&mutex_query);

                log_info(logger, "## Query <%d>: Se recibe la Query. El path de operaciones es: <%s>",
                        query.qid, query.path_query);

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

