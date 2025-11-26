#ifndef WORKER_H
#define WORKER_H

#include <commons/log.h>
#include <commons/collections/list.h>

typedef struct {
    int qid;
    char* path_query;
    int pc;
} t_query;

typedef struct{
    int qid;
    char* path;
    t_list* instrucciones;
} t_query_data;

void handshake_worker_storage(t_log* logger, char* identificador);
void handshake_worker_master(t_log* logger, char* identificador);

t_query recibir_query(int socket_master);

t_list* cargar_instrucciones(char* path_script, t_log* logger);

t_query_data* query_data_cargar_o_guardar(int qid, char* path_script, t_log* logger);

int ejecutar_instruccion(int query_id, char* linea_original, t_log* logger, int pc);

void storage_create(char* nombre_archivo, char* nombre_tag, int query_id);
void storage_truncate(char* nombre_archivo, char* nombre_tag, int nuevo_tamanio, int query_id);
void memoria_write(char* nombre_archivo, char* nombre_tag, int base_direccion, char* contenido, int query_id);
void memoria_read(char* nombre_archivo, char* nombre_tag, int base_direccion, int tamanio_lectura, int query_id, char* buffer_leido);
void storage_tag(char* src_file, char* src_tag, char* dst_file, char* dst_tag, int query_id);
void storage_commit(char* nombre_archivo, char* nombre_tag, int query_id);
void memoria_flush(char* nombre_archivo, char* nombre_tag, int query_id);
void storage_delete(char* nombre_archivo, char* nombre_tag, int query_id);

void free_query_data(t_query_data* query);


void flush_lista_paginas(t_list* lista, int qid);
void memoria_flush_todos(int query_id);

//Manejos de errores storage
void manejar_error_storage(int cod_op, int query_id, char* file, char* tag, t_log* logger);

#endif