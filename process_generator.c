#include "headers.h"

void clearResources(int);

int main(int argc, char * argv[])
{
    signal(SIGINT, clearResources);
    
    // 1. Read the input files
    FILE *input_file = fopen("processes.txt", "r");
    if (input_file == NULL) {
        perror("Error opening input file");
        exit(EXIT_FAILURE);
    }

    // Count number of processes
    int process_count = 0;
    char line[100];
    while (fgets(line, sizeof(line), input_file)) {
        if (line[0] != '#') { // Skip comment lines
            process_count++;
        }
    }
    rewind(input_file);

    // Allocate memory for processes
    Process *processes = malloc(process_count * sizeof(Process));
    if (processes == NULL) {
        perror("Memory allocation failed");
        exit(EXIT_FAILURE);
    }

    // Read process data
    int index = 0;
    while (fgets(line, sizeof(line), input_file)) {
        if (line[0] != '#') {
            sscanf(line, "%d %d %d %d %d", 
                  &processes[index].id, 
                  &processes[index].arrival_time,
                  &processes[index].running_time,
                  &processes[index].priority,
                  &processes[index].memsize);
            index++;
        }
    }
    fclose(input_file);

    // 2. Ask user for scheduling algorithm and parameters
    int algorithm_choice;
    int quantum = 0; // Only used for RR
    
    printf("Choose scheduling algorithm:\n");
    printf("1. Non-preemptive Highest Priority First (HPF)\n");
    printf("2. Shortest Remaining Time Next (SRTN)\n");
    printf("3. Round Robin (RR)\n");
    printf("Enter your choice (1-3): ");
    scanf("%d", &algorithm_choice);
    
    if (algorithm_choice == 3) {
        printf("Enter time quantum for Round Robin: ");
        scanf("%d", &quantum);
    }

    // 3. Initiate and create scheduler and clock processes
    pid_t clock_pid = fork();
    if (clock_pid == 0) {
        execl("./clk.out", "clk.out", NULL);
        perror("Error starting clock");
        exit(EXIT_FAILURE);
    }
    // 5. Create data structure for processes and send to scheduler at appropriate time
    int msgq_id = msgget(IPC_PRIVATE, 0666 | IPC_CREAT);
    if (msgq_id == -1) {
        perror("Error creating message queue");
        exit(EXIT_FAILURE);
    }
    char msgq_id_str[20];
    sprintf(msgq_id_str, "%d", msgq_id);
    pid_t scheduler_pid = fork();
    if (scheduler_pid == 0) {
        char quantum_str[10];
        if (algorithm_choice == 3) {
            sprintf(quantum_str, "%d", quantum);
        }
        char *scheduler_args[] = {
            "./scheduler.out",                     // arg 0 program name
            (algorithm_choice == 1) ? "HPF" :      // arg 1 algo
            (algorithm_choice == 2) ? "SRTN" : "RR",
            (algorithm_choice == 3) ? quantum_str : "0",  // arg 2 quantum
            msgq_id_str,                                   // arg 3 msgq_id
                       NULL                                   // Terminating NULL
        };
        execv("./scheduler.out", scheduler_args);
        perror("Error starting scheduler");
        exit(EXIT_FAILURE);
    }

    // Initialize clock for process generator
    initClk();
    
    int current_time = 0;
    int sent_processes = 0;
    int next_process_index = 0;

    ProcessMessage msg;
    msg.mtype = 1; // Message type for new process
    while (sent_processes < process_count) {
        current_time = getClk();
        
        // Check if any process arrives at current time
        for (int i = next_process_index; i < process_count; i++) {
            if (processes[i].arrival_time == current_time) {
                msg.process = processes[i];
                
                if (msgsnd(msgq_id, &msg, sizeof(ProcessMessage), 0) == -1) {
                    perror("Error sending process to scheduler");
                } else {
                    sent_processes++;
                    next_process_index++;
                    printf("Message sent, Processes sent: %d\n", sent_processes);
                }
            } else break;
        }
        while(current_time == getClk());
    }
    msg.mtype = 2; // Message type for end of processes
    msgsnd(msgq_id, &msg, sizeof(ProcessMessage), 0);
    // Wait for scheduler to finish
    waitpid(scheduler_pid, NULL, 0);
    
    free(processes);
    msgctl(msgq_id, IPC_RMID, NULL);
    
    // 7. Clear clock resources
    destroyClk(true);
    
    return 0;
}

void clearResources(int signum)
{
    // Remove message queue if it exists
    int msgq_id = msgget(IPC_PRIVATE, 0666);
    if (msgq_id != -1) {
        msgctl(msgq_id, IPC_RMID, NULL);
    }

    // Kill child processes (clock and scheduler)
    killpg(getpgrp(), SIGKILL);

    // Cleanup shared memory
    int shmid = shmget(SHKEY, 4, 0444);
    if (shmid != -1) {
        shmctl(shmid, IPC_RMID, NULL);
    }

    printf("Process generator terminating!\n");
    exit(signum);
}