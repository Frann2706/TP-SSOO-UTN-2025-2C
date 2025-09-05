#include "thread_interpreter.h"
#include <worker.h>
#include <thread_listener.h>
#include <pthread.h>
#include <commons/log.h>


extern pthread_mutex_t mutex_query;
extern bool laburo;


void* thread_interpreter(void* arg){

    while (1){
        pthread_mutex_lock(&mutex_query);

        while (laburo == false){
            /* algo qcy */
        }

        int qid = query_id;





        
    }
    

}