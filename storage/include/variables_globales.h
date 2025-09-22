#ifndef GLOBALES_H
#define GLOBALES_H

#include <commons/log.h>
#include <stdbool.h>
#include <structs.h>     
#include <commons/bitarray.h>

// Variables globales del módulo storage
extern char* punto_montaje;
extern t_log* logger;
extern bool fresh_start;
extern int block_size;
extern int cant_bloques;
extern t_storage_fs* fs;
extern bool fresh_start;
extern int retardo_operacion;
extern int retardo_aceso_bloque;
extern t_bitarray* bitmap;
extern int fs_size;

#endif // GLOBALES_H