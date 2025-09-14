#ifndef STORAGE_H
#define STORAGE_H

#include <commons/log.h>
#include <commons/config.h>
#include <socket_utils.h>

static int mkdir_si_no_existe(const char* dir);

bool montar_o_formatear_fs(void);

int setear_o_usar_fs(t_log* logger, char* punto_montaje, bool fresh_start, int fs_size, int block_size);


#endif