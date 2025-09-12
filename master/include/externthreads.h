#ifndef EXTERNTHREADS_H
#define EXTERNTHREADS_H

#include <commons/log.h>

/* Registro / limpieza de conexiones*/
void registrar_worker(int sock, const char* ident, t_log* logger);
void quitar_worker_por_sock(int sock);

void registrar_qc_query(int qc_sock, const char* path, int prioridad, t_log* logger);
void limpiar_qc_por_sock(int qc_sock);
int cantidad_workers(void);

t_qc_query* buscar_qc_por_sock(int qc_sock);
t_qc_query* buscar_qc_por_id(int query_id);
void intentar_despachar(t_log* logger);
void enviar_ejecutar_query(int sock, int qid, char* path, int pc);


#endif