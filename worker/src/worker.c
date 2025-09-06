#include "worker.h"
#include <op_code.h>
#include <protocolo.h>
#include <commons/log.h>
#include <socket_utils.h>

extern int socket_storage;
extern int socket_master;
extern int block_size;
extern t_log* logger;
bool laburo = false;

void handshake_worker_storage(t_log* logger){
    int cod_op;
    cod_op = HANDSHAKE_STORAGE;
    send(socket_storage, &cod_op, sizeof(int),0);

    cod_op = recibir_operacion(socket_storage, logger);
    if (cod_op != HANDSHAKE_WORKER){
        log_error(logger, "No recibí handshake de Storage");
        exit(EXIT_FAILURE);
    }

    t_list* lista = recibir_paquete(socket_storage);
    int* bloque = list_get(lista, 0);
    block_size = *bloque;
    
    free(bloque);
    list_destroy_and_destroy_elements(lista, free);

}

void handshake_worker_master(t_log* logger, char* identificador){
    t_paquete *paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = HANDSHAKE_MASTER;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(identificador) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, identificador, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2 * sizeof(int);

	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_master, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

t_query recibir_query(socket_master){
    
    t_query aux_query;

    t_list* query_control = recibir_paquete(socket_master);
    int* aux_qid = list_get(query_control, 0);
    aux_query.path_query = list_get(query_control, 1);
    int* aux_pc = list_get(query_control, 2);
    aux_query.qid = *aux_qid;
    aux_query.pc = *aux_pc;

    free(aux_qid);
    free(aux_pc);
    list_destroy_and_destroy_elements(query_control, free);
    return aux_query;
}