#include "headers.h"


int remainingtime;

int main(int argc, char * argv[])
{
    initClk();

    int id = atoi(argv[1]);
    remainingtime = atoi(argv[2]);
    int priority = atoi(argv[3]);
    int processq_id = atoi(argv[4]);
    
    printf("Process %d started with runtime %d and priority %d\n", id, remainingtime, priority);
    
    for(int i = 0; i < remainingtime; ++i){
        sleep(1);
    }
 
    // yeb3at lel scheduler en el process 5alas
    TerminationMessage msg;
    msg.mtype = 2; 
    msg.pid = id; 
    msg.finish_time = getClk(); 
    
    msgsnd(processq_id, &msg, sizeof(TerminationMessage), 0); 
    
    destroyClk(false);

    return 0;
}