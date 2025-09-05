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

    //nc como recibir Santi, ayudame con esto y que quede
    // block_size = la porqueria que recibimos
    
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