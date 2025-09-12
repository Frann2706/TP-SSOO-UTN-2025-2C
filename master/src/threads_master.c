#include "threads_master.h"
#include "externthreads.h"

#include <op_code.h>
#include <protocolo.h>
#include <socket_utils.h>

#include <commons/collections/list.h>
#include <commons/log.h>

#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>

/* ========= Handler por cliente ========= */


void* atender_cliente(void* arg) {
    t_args_cliente* a = (t_args_cliente*)arg;
    int   sock   = a->socket_cliente;
    t_log* logger = a->logger;
    free(a);

    int rol = 0; // 0 desconocido, 1 worker, 2 qc

    while (1) {
        int op = recibir_operacion(sock, logger);
        
        if (op == -1) {
            if (rol == 1) quitar_worker_por_sock(sock);
            else if (rol == 2) limpiar_qc_por_sock(sock);
            close(sock);
            break;
        }

        switch (op) {

            /* ---- WORKER: handshake + registro ---- */
            case HANDSHAKE_MASTER: {
                rol = 1;
                char* ident = recibir_nombre(sock, logger);   // utils
                if (!ident) {
                    // no registramos nada si el handshake falló
                    break;
                }
                registrar_worker(sock, ident, logger);
                free(ident); // lo alocó utils
                break;
            }

            /* ---- QUERY CONTROL: llegada de path y prioridad ---- */
            case OP_PATH_PRIORIDAD: {
                rol = 2;

                t_list* items = recibir_paquete(sock);
                if (!items || list_size(items) < 2) {
                    if (items) list_destroy_and_destroy_elements(items, free);
                    log_info(logger, "OP_PATH_PRIORIDAD inválido (fd=%d)", sock);
                    break;
                }

                char* path_in = list_get(items, 0);   // heap; con '\0'
                int*  prio_in = list_get(items, 1);   // heap; sizeof(int)

                int prioridad = (prio_in ? *prio_in : 0);
                if (prioridad < 0) prioridad = 0;     // por las dudas

                registrar_qc_query(sock, path_in, prioridad, logger);

                // liberar items (NO liberes path_in ni prio_in aparte; ya los libera esta función)
                list_destroy_and_destroy_elements(items, free);
                break;
            }


            case OP_WORKER_LECTURA: {} // EN ESTE CASE RECIBIMOS LAS LECTURAS DEL WORKER Y SE LAS PASAMOS AL QUERY

            case OP_WORKER_FIN_QUERY: {} // ACA MARCAMOS EL WORKER LIBRE Y ?LIBERAMOS LA QUERY?(CREO)

            case WTF_ERROR: {} // ACA LLEGA SI HAY UN ERROR AAAAAAAA (queda qid + pc)


            default:{
                // Por ahora ignoramos otros opcodes (se agregarán con el planificador)
                break;
            }
                
        }
    }

    return NULL;
}

/* ========= Aceptor principal ========= */

void iniciar_servidores(int puerto, t_log* logger) {
 
    int sock_srv = iniciar_servidor(puerto, logger);
    if (sock_srv < 0) {
        log_error(logger, "Master: no se pudo abrir el puerto %d", puerto);
        return;
    }
    log_info(logger, "Master escuchando en puerto %d ...", puerto);

    while (1) {
        int sock_cli = esperar_cliente(sock_srv, logger);
        if (sock_cli < 0) {
            if (errno == EINTR) continue;
            log_error(logger, "Master: error aceptando cliente");
            continue;
        }

        pthread_t th;
        t_args_cliente* args = malloc(sizeof *args);
        args->socket_cliente = sock_cli;
        args->logger = logger;
        pthread_create(&th, NULL, atender_cliente, args);
        pthread_detach(th);
    }
}
