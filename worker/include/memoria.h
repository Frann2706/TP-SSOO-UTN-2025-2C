#ifndef MEMORIA_H_
#define MEMORIA_H_

#include <stdbool.h>
#include <stdint.h>
#include <commons/collections/list.h>
#include <commons/collections/dictionary.h>
#include <commons/log.h>
#include <commons/bitarray.h>
#include <pthread.h>



// ESTRUCTURAS


// Entrada de la tabla de páginas
typedef struct {
    char* file;                // nombre del File
    char* tag;                 // nombre del Tag
    int nro_pagina;            // nro de página lógica
    int marco;                 // marco físico donde está (o -1 si no)
    bool presente;             // bit de presencia
    bool modificada;           // bit de modificado
    bool uso;                  // bit de uso (para CLOCK-M)
    int ultima_ref;       // timestamp (para LRU)
} t_pagina;


// VARIABLES GLOBALES

extern void* memoria_interna;                // malloc de TAM_MEMORIA
extern t_bitarray* bitmap_marcos;            // bitmap de marcos libres/ocupados
extern int cant_marcos;                      // cantidad total de marcos
extern int tam_marco;                        // tamaño de cada marco
extern t_dictionary* tablas_paginas;         // diccionario: "File:Tag" -> lista de páginas
extern t_pagina** tabla_marcos;              // Array de paginas en memoria para implementar algoritmos de reemplazo mas facil 

extern pthread_mutex_t mutex_memoria_interna;
extern pthread_mutex_t mutex_marcos;
extern pthread_mutex_t mutex_tablas_paginas;

// FUNCIONES

// Leer config de memoria 
void cargar_configuracion();

// Inicializa la memoria principal
void inicializar_memoria(int tam_memoria, int block_size, t_log* logger);

// Busca un marco libre en el bitmap
int obtener_marco_libre();

// Marca un marco como ocupado o libre en el bitmap
void marcar_marco(int nro_marco, bool ocupado);

// Devuelve puntero al inicio de un marco en memoria_interna
void* direccion_marco(int nro_marco);

// Busca una página en la tabla de páginas
t_pagina* buscar_pagina(char* file, char* tag, int nro_pagina);

// Crea la entrada de página y la agrega a la tabla
t_pagina* crear_pagina(char* file, char* tag, int nro_pagina);

// Libera el espacio de memoria y las estrucutras administrativas
void liberar_memoria(void);

void liberar_tabla_paginas(void* tabla);

void destruir_pagina(void* elem);

// Por revisar //

t_pagina* obtener_pagina(char* file, char* tag, int nro_pagina, int qid, int* error_code);
int leer_bytes_y_enviar(char* file, char* tag, int dir_base, int tamanio, int socket_master, t_log* logger, int query_id);
int escribir_bytes(char* file, char* tag, int direccion_logica, void* buffer, int tamanio, t_log* logger, int query_id);

int reemplazar_pagina(void);

// Algorimos de Reemplazo
int reemplazar_pagina(void);
int reemplazo_LRU(void);
int reemplazo_CLOCKM(void);


int escribir_pagina_en_storage(t_pagina* pagina, int query_id);

#endif /* MEMORIA_H_ */