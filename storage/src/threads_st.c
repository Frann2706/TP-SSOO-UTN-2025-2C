#include "threads_st.h"
#include <storage.h>
#include <socket_utils.h>
#include <commons/log.h>
#include <commons/string.h>
#include <stdlib.h>
#include <string.h>
#include <protocolo.h>
#include <op_code.h>
#include <handlers.h>
#include <pthread.h>
#include <semaphore.h>

//acepta conexiones, inicia un hilo por cliente

void iniciar_servidor_storage(t_log* logger, int puerto) {
    int socket_servidor = iniciar_servidor(puerto, logger);
    log_info(logger, "Servidor de Memoria escuchando en el puerto %d", puerto);

    while (1) {
        int socket_cliente = esperar_cliente(socket_servidor, logger);

        if (socket_cliente == -1) {
            log_error(logger, "Error aceptando cliente");
            continue;
        }

        t_args_server* args = malloc(sizeof(t_args_server));
        args->socket_cliente = socket_cliente;
        args->logger = logger;

        pthread_t hilo_cliente;
        pthread_create(&hilo_cliente, NULL, atender_cliente, (void*)args);
        pthread_detach(hilo_cliente); 
    }
}

void* atender_cliente(void* args) {
    t_args_server* datos = (t_args_server*) args;
    int socket_cliente = datos->socket_cliente;
    t_log* logger = datos->logger;
    free(datos);

    while (1) {
        
        int cod_op = recibir_operacion(socket_cliente, logger);

        switch (cod_op) {
            
            case OP_CREATE:{
                handle_create(socket_cliente, logger);
                break;   
            }
            
            case OP_TRUNCATE:{
                handle_truncate(socket_cliente, logger);
                break; 
            }
            
            case OP_TAG:{    
                handle_tag(socket_cliente, logger);
                break;     
            }
            
            case OP_COMMIT:{
                handle_commit(socket_cliente, logger);
                break;     
            }
            
            case OP_READ_BLOCK:{  
                //handle_read_block(socket_cliente, logger);
                break;
            }
            
            case OP_WRITE_BLOCK:{
                //handle_write_block(socket_cliente, logger);
                break;
            }
            
            case OP_DELETE:{
                handle_delete(socket_cliente, logger);
                break;
            }

            case HANDSHAKE_STORAGE:{
                handle_handshake_storage(socket_cliente, logger);
                break;
            }

            case OP_PEDIR_PAGINA:{
                handle_pagina_bloque(socket_cliente, logger);
                break;
            }

            case -1:{
                quitar_worker_por_socket(socket_cliente);
                liberar_conexion(socket_cliente);
                break;
            }
            
            default:{
                log_warning(logger, "Código no manejado: %d", cod_op);
                break;
            }
            
        }

    }
    return NULL;
}