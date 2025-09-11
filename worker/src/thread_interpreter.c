#include "thread_interpreter.h"
#include <worker.h>
#include <thread_listener.h>
#include <pthread.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <semaphore.h>
#include <commons/string.h>
#include <op_code.h>
#include <protocolo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>

extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
extern bool laburo;
extern int tam_memoria;
extern int retardo_memoria;
extern char* algoritmo;
extern char* path_queries;

extern sem_t sem_execute;

extern bool flag_desalojo_atomico;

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

            if (flag_desalojo_atomico){

                // Haces el flush IMPLICITO

                log_info(logger, "## Query %d: Desalojada por pedido del Master", qid);
                
                t_paquete *p = malloc(sizeof(t_paquete));
                p->codigo_operacion = DESALOJO_RESPUESTA_OK; // <- tu nuevo opcode
                p->buffer = malloc(sizeof(t_buffer));
                p->buffer->size = sizeof(int) * 2;
                p->buffer->stream = malloc(p->buffer->size);
                memcpy(p->buffer->stream, &qid, sizeof(int));
                memcpy((char*)p->buffer->stream + sizeof(int), &pc_inicial, sizeof(int));

                int bytes = p->buffer->size + 2 * sizeof(int);
                void *a_enviar = serializar_paquete(p, bytes);
                send(socket_master, a_enviar, bytes, 0);

                free(a_enviar);
                eliminar_paquete(p);

                log_info(logger, "DESALOJO PRE-EJECUCION");

                flag_desalojo_atomico = false;
                break;
            }  

            char* linea = list_get(my_query->instrucciones, pc_inicial);

            ejecutar_instruccion(qid, linea, logger, pc_inicial);
            pc_inicial++;
            
            if (flag_desalojo_atomico){

                // Haces el flush IMPLICITO

                log_info(logger, "## Query %d: Desalojada por pedido del Master", qid);
                
                t_paquete *p = malloc(sizeof(t_paquete));
                p->codigo_operacion = DESALOJO_RESPUESTA_OK; // <- tu nuevo opcode
                p->buffer = malloc(sizeof(t_buffer));
                p->buffer->size = sizeof(int) * 2;
                p->buffer->stream = malloc(p->buffer->size);
                memcpy(p->buffer->stream, &qid, sizeof(int));
                memcpy((char*)p->buffer->stream + sizeof(int), &pc_inicial, sizeof(int));

                int bytes = p->buffer->size + 2 * sizeof(int);
                void *a_enviar = serializar_paquete(p, bytes);
                send(socket_master, a_enviar, bytes, 0);

                free(a_enviar);
                eliminar_paquete(p);

                log_info(logger, "DESALOJO POST-EJECUCION");

                flag_desalojo_atomico = false;
                break;
            }       

        }

    }
    return NULL;
}