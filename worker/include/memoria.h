#ifndef MEMORIA_H_
#define MEMORIA_H_

#include <stdbool.h>
#include <stdint.h>
#include <commons/collections/list.h>
#include <commons/collections/dictionary.h>
#include <commons/log.h>
#include <commons/bitarray.h>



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
    uint64_t ultima_ref;       // timestamp (para LRU)
} t_pagina;


// VARIABLES GLOBALES

extern void* memoria_interna;        // malloc de TAM_MEMORIA
extern t_bitarray* bitmap_marcos;       // bitmap de marcos libres/ocupados
extern int cant_marcos;              // cantidad total de marcos
extern int tam_marco;                // tamaño de cada marco
extern t_dictionary* tablas;         // diccionario: "File:Tag" -> lista de páginas


// FUNCIONES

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

#endif /* MEMORIA_H_ */