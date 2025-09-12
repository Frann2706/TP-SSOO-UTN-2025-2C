#include "storage.h"
#include <commons/string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

extern char* punto_montaje;
extern t_log* logger;
extern int cant_bloques;
extern bool fresh_start;
extern int block_size;


static int mkdir_si_no_existe(const char* dir) {
    if (mkdir(dir, 0777) == -1 && errno != EEXIST) return -1;
    return 0;
}

bool montar_o_formatear_fs(void) {
    // 1) Dirs base
    if (mkdir_si_no_existe(punto_montaje) == -1) {
        log_error(logger, "No pude crear %s", punto_montaje);
        return false;
    }
    char* dir_phys  = string_from_format("%s/physical_blocks", punto_montaje);
    char* dir_files = string_from_format("%s/files", punto_montaje);
    if (mkdir_si_no_existe(dir_phys) == -1 || mkdir_si_no_existe(dir_files) == -1) {
        log_error(logger, "No pude crear dirs base");
        free(dir_phys); free(dir_files);
        return false;
    }

    // 2) bitmap.bin (tamaño ceil(cant_bloques/8))
    char* path_bitmap = string_from_format("%s/bitmap.bin", punto_montaje);
    int fd_bm = open(path_bitmap, O_RDWR | O_CREAT, 0666);
    if (fd_bm < 0) { log_error(logger, "No pude abrir %s", path_bitmap); goto FAIL; }
    size_t bytes_bitmap = (cant_bloques + 7) / 8;
    if (ftruncate(fd_bm, bytes_bitmap) == -1) { log_error(logger, "ftruncate bitmap"); goto FAIL; }

    // Si fresh, limpiar y reservar bit 0
    if (fresh_start) {
        // escribir ceros
        void* zeros = calloc(1, bytes_bitmap);
        if (!zeros) { log_error(logger, "calloc bitmap"); goto FAIL; }
        if (write(fd_bm, zeros, bytes_bitmap) != (ssize_t)bytes_bitmap) { free(zeros); goto FAIL; }
        free(zeros);
        // setear bit 0 a 1 (bloque 0 reservado)
        lseek(fd_bm, 0, SEEK_SET);
        unsigned char b0 = 0x01; // LSB_FIRST -> bit0
        if (write(fd_bm, &b0, 1) != 1) goto FAIL;
    }
    close(fd_bm);

    // 3) physical_blocks: crear N archivos de tamaño BLOCK_SIZE
    for (int i = 0; i < cant_bloques; i++) {
        char* path_block = string_from_format("%s/block%04d.dat", dir_phys, i);
        int fd = open(path_block, O_RDWR | O_CREAT, 0666);
        if (fd < 0) { log_error(logger, "No pude crear %s", path_block); free(path_block); goto FAIL2; }
        if (ftruncate(fd, block_size) == -1) { log_error(logger, "ftruncate %s", path_block); close(fd); free(path_block); goto FAIL2; }
        close(fd);
        free(path_block);
    }

    // 4) blocks_hash_index.config
    char* path_hash = string_from_format("%s/blocks_hash_index.config", punto_montaje);
    FILE* fhash = fopen(path_hash, fresh_start ? "w" : "a+");
    if (!fhash) { log_error(logger, "No pude abrir %s", path_hash); goto FAIL2; }
    fclose(fhash);

    // 5) initial_file/BASE si fresh
    if (fresh_start) {
        char* dir_file          = string_from_format("%s/files/initial_file", punto_montaje);
        char* dir_tag           = string_from_format("%s/BASE", dir_file);
        char* dir_logical       = string_from_format("%s/logical_blocks", dir_tag);
        mkdir_si_no_existe(dir_file);
        mkdir_si_no_existe(dir_tag);
        mkdir_si_no_existe(dir_logical);

        // metadata.config
        char* path_meta = string_from_format("%s/metadata.config", dir_tag);
        FILE* fmeta = fopen(path_meta, "w");
        if (!fmeta){ 
            log_error(logger, "No pude crear %s", path_meta); free(path_meta); goto INIT_FAIL; 
            }
    
        fprintf(fmeta, "TAMANO=%d\nBLOCKS=[0]\nESTADO=COMMITED\n", block_size);
        fclose(fmeta);
        free(path_meta);

        // hard link lógico 000000 -> físico block0000
        char* path_logical = string_from_format("%s/000000.dat", dir_logical);
        char* path_phys0   = string_from_format("%s/block%04d.dat", dir_phys, 0);
        // llenar block0 con '0'
        int fd0 = open(path_phys0, O_WRONLY);
        if (fd0 >= 0) {
            // escribir '0' * BLOCK_SIZE
            for (int i = 0; i < block_size; i++) write(fd0, "0", 1);
            close(fd0);
        }
        // crear hard link
        link(path_phys0, path_logical);

        // (opcional) agregar MD5 de block0 al índice (si ya lo tenés implementado)

        free(path_logical); free(path_phys0);
    INIT_FAIL:
        free(dir_file); free(dir_tag); free(dir_logical);
        log_info(logger, "FS formateado (fresh start)");
    } else {
        log_info(logger, "FS montado (datos existentes)");
    }

    free(dir_phys); free(dir_files); free(path_bitmap); free(path_hash);
    return true;

FAIL:
    if (fd_bm >= 0) close(fd_bm);
FAIL2:
    free(dir_phys); free(dir_files); free(path_bitmap); free(path_hash);
    return false;
}