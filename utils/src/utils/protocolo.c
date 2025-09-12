#include "protocolo.h"
#include <commons/log.h>
#include <commons/collections/list.h>
#include <stdio.h>
#include <netdb.h>
#include "op_code.h"

void enviar_mensaje(char *mensaje, int socket_cliente, t_log *logger){
	t_paquete *paquete = malloc(sizeof(t_paquete));

	paquete->codigo_operacion = MENSAJE;
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = strlen(mensaje) + 1;
	paquete->buffer->stream = malloc(paquete->buffer->size);
	memcpy(paquete->buffer->stream, mensaje, paquete->buffer->size);

	int bytes = paquete->buffer->size + 2 * sizeof(int);

	void *a_enviar = serializar_paquete(paquete, bytes);

	send(socket_cliente, a_enviar, bytes, 0);

	free(a_enviar);
	eliminar_paquete(paquete);
}

void recibir_mensaje(int socket_cliente, t_log *logger)
{
	int size;
	char *buffer = recibir_buffer(&size, socket_cliente);
	log_info(logger, "Me llego el mensaje %s", buffer);
	free(buffer);
}

char* recibir_nombre(int socket_cliente, t_log *logger)
{
	int size;
	char *buffer = recibir_buffer(&size, socket_cliente);
	return buffer;
}

void *recibir_buffer(int *size, int socket_cliente)
{
	void *buffer;

	recv(socket_cliente, size, sizeof(int), MSG_WAITALL);
	buffer = malloc(*size);
	recv(socket_cliente, buffer, *size, MSG_WAITALL);

	return buffer;
}

void crear_buffer(t_paquete *paquete)
{
	paquete->buffer = malloc(sizeof(t_buffer));
	paquete->buffer->size = 0;
	paquete->buffer->stream = NULL;
}

int recibir_operacion(int socket_cliente, t_log *logger)
{
	int cod_op;
	int bytes_recibidos = recv(socket_cliente, &cod_op, sizeof(int), MSG_WAITALL);
	if (bytes_recibidos > 0)
	{
		return cod_op;
	}
	else
	{
		log_error(logger, "Error al recibir código de operación");
		close(socket_cliente);
		return -1;
	}
}

t_list *recibir_paquete(int socket_cliente)
{
	int size;
	int desplazamiento = 0;
	void *buffer;
	t_list *valores = list_create();
	int tamanio;

	buffer = recibir_buffer(&size, socket_cliente);
	while (desplazamiento < size)
	{
		memcpy(&tamanio, buffer + desplazamiento, sizeof(int));
		desplazamiento += sizeof(int);
		char *valor = malloc(tamanio);
		memcpy(valor, buffer + desplazamiento, tamanio);
		desplazamiento += tamanio;
		list_add(valores, valor);
	}
	free(buffer);
	return valores;
}

void *serializar_paquete(t_paquete *paquete, int bytes)
{
	void *magic = malloc(bytes);
	int desplazamiento = 0;

	memcpy(magic + desplazamiento, &(paquete->codigo_operacion), sizeof(int));
	desplazamiento += sizeof(int);
	memcpy(magic + desplazamiento, &(paquete->buffer->size), sizeof(int));
	desplazamiento += sizeof(int);
	memcpy(magic + desplazamiento, paquete->buffer->stream, paquete->buffer->size);
	desplazamiento += paquete->buffer->size;

	return magic;
}

void eliminar_paquete(t_paquete *paquete)
{
    if (paquete == NULL) return;
    if (paquete->buffer != NULL) {
        if (paquete->buffer->stream != NULL)
            free(paquete->buffer->stream);
        free(paquete->buffer);
    }
    free(paquete);
}

void liberar_conexion(int socket_cliente)
{
	close(socket_cliente);
}

void enviar_path_y_prioridad(int sock, char* path, int prioridad) {
    t_paquete *p = malloc(sizeof(t_paquete));
    p->codigo_operacion = OP_PATH_PRIORIDAD;
    p->buffer = malloc(sizeof(t_buffer));

    int len_path = (int)strlen(path) + 1; // incluye '\0'
    int sz = (sizeof(int)+len_path) + (sizeof(int)+sizeof(int));
    p->buffer->size = sz;
    p->buffer->stream = malloc(sz);

    int desp = 0, item_int = sizeof(int);
    memcpy(p->buffer->stream + desp, &len_path, sizeof(int)); desp += sizeof(int);
    memcpy(p->buffer->stream + desp, path, len_path);         desp += len_path;

    memcpy(p->buffer->stream + desp, &item_int, sizeof(int)); desp += sizeof(int);
    memcpy(p->buffer->stream + desp, &prioridad, item_int);   desp += item_int;

    int total = p->buffer->size + 2*sizeof(int);
    void *ser = serializar_paquete(p, total);
    send(sock, ser, total, 0);
    free(ser); eliminar_paquete(p);
}


// ======= AGARREN ESTAS FUNCIONES SON UNAS PINZAS DE CIRUGIA =======
void cargar_int_buffer(t_buffer* buffer, int value) {
    if (!buffer) return;

    int item_size = (int)sizeof(int);
    int old_size  = buffer->size;
    int new_size  = old_size + sizeof(int) + item_size; // [len][data]

    buffer->stream = realloc(buffer->stream, new_size);

    // escribir tamaño del ítem
    memcpy((char*)buffer->stream + old_size, &item_size, sizeof(int));
    // escribir datos del ítem
    memcpy((char*)buffer->stream + old_size + sizeof(int), &value, item_size);

    buffer->size = new_size;
}

void cargar_string_buffer(t_buffer* buffer, const char* str) {
    if (!buffer || !str) return;

    int item_size = (int)strlen(str) + 1; // con '\0'
    int old_size  = buffer->size;
    int new_size  = old_size + sizeof(int) + item_size;

    buffer->stream = realloc(buffer->stream, new_size);

    memcpy((char*)buffer->stream + old_size, &item_size, sizeof(int));
    memcpy((char*)buffer->stream + old_size + sizeof(int), str, item_size);

    buffer->size = new_size;
}

// Versión genérica: agrega cualquier blob al paquete
void agregar_a_paquete(t_paquete* paquete, const void* valor, int tamanio) {
    if (!paquete || !paquete->buffer || !valor || tamanio < 0) return;

    int old_size = paquete->buffer->size;
    int new_size = old_size + sizeof(int) + tamanio;

    paquete->buffer->stream = realloc(paquete->buffer->stream, new_size);

    memcpy((char*)paquete->buffer->stream + old_size, &tamanio, sizeof(int));
    memcpy((char*)paquete->buffer->stream + old_size + sizeof(int), valor, tamanio);

    paquete->buffer->size = new_size;
}

// Envía [op_code][buffer_size][buffer_stream]
// Devuelve bytes enviados o -1 en error
int enviar_paquete(t_paquete* paquete, int socket_cliente) {
    if (!paquete || !paquete->buffer) return -1;

    int bytes = paquete->buffer->size + 2 * (int)sizeof(int);
    void* a_enviar = serializar_paquete(paquete, bytes);
    if (!a_enviar) return -1;

    // loop para evitar short writes
    int total = 0;
    while (total < bytes) {
        int sent = send(socket_cliente, (char*)a_enviar + total, bytes - total, 0);
        if (sent <= 0) { // error o peer cerrado
            free(a_enviar);
            return -1;
        }
        total += sent;
    }

    free(a_enviar);
    return total;
}