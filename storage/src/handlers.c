#include <commons/log.h>
#include <sys/socket.h>
#include <stdlib.h>
#include <string.h>
#include <op_code.h>
#include <commons/collections/list.h>
#include <protocolo.h>

extern bool fresh_start;
extern int retardo_operacion;
extern int retardo_aceso_bloque;
extern char* punto_montaje;

extern int fs_size;
//extern int block_size;

void handle_create(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_CREATE de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_truncate(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_TRUNCATE de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_tag(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_TAG de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_commit(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_COMMIT de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_read_block(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_READ_BLOCK de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_write_block(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_WRITE_BLOCK de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_delete(int socket_cliente, t_log* logger){
    log_info(logger, "Recibi OP_DELETE de un cliente");

    int resultado_ok = 1;
    send(socket_cliente, &resultado_ok, sizeof(int), 0);
}

void handle_handshake_storage(int socket_cliente, t_log* logger) {
    log_info(logger, "Recibí HANDSHAKE_STORAGE de un Worker");

    // Responder handshake simple (envía solo el código)
    // int cod_op = HANDSHAKE_WORKER;
    // send(socket_cliente, &cod_op, sizeof(int), 0);

    // Enviar block_size como paquete
    int block_size = 4096; // o el valor real de config

    t_paquete* paquete = malloc(sizeof(t_paquete));
    paquete->codigo_operacion = HANDSHAKE_WORKER;
    crear_buffer(paquete); // Inicializa el buffer dentro del paquete

    cargar_int_buffer(paquete->buffer, block_size);

    enviar_paquete(paquete, socket_cliente);

    eliminar_paquete(paquete);
}