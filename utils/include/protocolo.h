#ifndef PROTOCOLO_H
#define PROTOCOLO_H
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <commons/log.h>
#include <commons/collections/list.h>
#include <commons/string.h>
#include "op_code.h"

typedef struct
{
	int size;
	void* stream;
} t_buffer;

typedef struct
{
	op_code codigo_operacion;
	t_buffer* buffer;
} t_paquete;


void enviar_mensaje(char* mensaje, int socket_cliente,t_log* logger);

void recibir_mensaje(int socket_cliente,t_log* logger);

char* recibir_nombre(int socket_cliente,t_log* logger);

void* recibir_buffer(int* size, int socket_cliente);

void crear_buffer(t_paquete* paquete);

void iterator(void* value);

int recibir_operacion(int,t_log* logger);

t_list* recibir_paquete(int socket_cliente);

void* serializar_paquete(t_paquete* paquete, int bytes);

void eliminar_paquete(t_paquete* paquete);

void liberar_conexion(int socket_cliente);

void enviar_path_y_prioridad(int sock, char* path, int prioridad);




///



void cargar_int_buffer(t_buffer* buffer, int value);
void cargar_string_buffer(t_buffer* buffer, const char* str);
void agregar_a_paquete(t_paquete* paquete, const void* valor, int tamanio);
int  enviar_paquete(t_paquete* paquete, int socket_cliente);



#endif