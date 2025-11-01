#ifndef HANDLERS_H
#define HANDLERS_H

#include <commons/log.h>

// Handler para operación CREATE
void handle_create(int socket_cliente, t_log* logger);

// Handler para operación TRUNCATE
void handle_truncate(int socket_cliente, t_log* logger);

// Handler para operación TAG
void handle_tag(int socket_cliente, t_log* logger);

// Handler para operación COMMIT
void handle_commit(int socket_cliente, t_log* logger);

// Handler para operación READ_BLOCK
void handle_read_block(int socket_cliente, t_log* logger);

// Handler para operación WRITE_BLOCK
void handle_write_block(int socket_cliente, t_log* logger);

// Handler para operación DELETE
void handle_delete(int socket_cliente, t_log* logger);

// Handler para operación HANDSHAKE_STORAGE
void handle_handshake_storage(int socket_cliente, t_log* logger);

// Handler para cuando nos piden pagina/bloque
void handle_pagina_bloque(int socket_cliente, t_log* logger);

#endif // HANDLERS_H