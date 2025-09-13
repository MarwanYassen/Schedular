#include "headers.h"

// Process Control Block structure
typedef struct {
    int id;
    int arrival_time;
    int total_time;
    int remaining_time;
    int priority;
    int start_time;
    int wait_time;
    int finish_time;
    int state; // 0: not arrived, 1: ready, 2: running, 3: finished
    pid_t pid;
    int memsize; 
} PCB;

// Memory block structure
typedef struct MemoryBlock {
    int start;
    int size;
    int is_free;
    int process_id;  // -1 if free
    struct MemoryBlock* left;
    struct MemoryBlock* right;
} MemoryBlock;



// Global variables
PCB *current_process; 
PCB *processes;
int process_count = 0;
int current_time = 0;
int running_pid = -1;
int end_signal_received = 0;
int msgq_id;
int processq_id;
char processq_id_str[20];
int quantum = 0;
char algorithm[5];
MemoryBlock* memory_root = NULL;
PCB* memory_waiting_queue[100]; // Arbitrary size, adjust as needed
int memory_waiting_count = 0;
FILE* memory_log;
FILE *logFile;
FILE *perfFile;

// Function prototypes
void initScheduler(int argc, char *argv[]);
void scheduleProcesses();
void HPF_Scheduler();
void SRTN_Scheduler();
void RR_Scheduler();
void startProcess(PCB *process);
void stopProcess(PCB *process);
void resumeProcess(PCB *process);
void finishProcess(PCB *process);
void handleTermination();
void receiveNewProcesses();
int updateProcessStates();
void logProcessState(int time, int pid, const char* state, int arrival, int total, int remain, int wait);
void calculatePerformanceMetrics();
void cleanup();
int roundUpPowerOf2(int n);
MemoryBlock* findMemoryBlock(MemoryBlock* block, int process_id);
void initMemory();
MemoryBlock* allocateRecursive(MemoryBlock* block, int size, int process_id);
int allocateMemory(int s, int process_id);
int freeRecursive(MemoryBlock* block, int process_id);
void tryAllocateWaitingProcesses();
void freeMemory(int process_id);
void freeMemoryTree(MemoryBlock* node);
void logMemoryOperation(int time, const char* operation, int size, int process_id, int start, int end);

int main(int argc, char *argv[])
{
    initScheduler(argc, argv);
    printf("scheduler initialized\n");
    
    // Initialize empty process array
    processes = malloc(100 * sizeof(PCB));
    if (processes == NULL) {
        perror("Memory allocation failed");
        exit(EXIT_FAILURE);
    }
    process_count = 0;
    
    scheduleProcesses();
    calculatePerformanceMetrics();
    cleanup();
    return 0;
}

void initScheduler(int argc, char *argv[])
{
    
    initClk();
    strcpy(algorithm, argv[1]);
    if (strcmp(algorithm, "RR") == 0) {
        quantum = atoi(argv[2]);
    }
    logFile = fopen("scheduler.log", "w");
    if(!logFile) {
        printf("Error opening scheduler.log");
        exit(EXIT_FAILURE);
    }
    perfFile = fopen("scheduler.perf", "w");
    if(!perfFile) {
        printf("Error opening scheduler.perf");
        exit(EXIT_FAILURE);
    }
    fprintf(logFile, "#At time x process y state arr w total z remain y wait k\n");
    msgq_id = atoi(argv[3]);
    processq_id = msgget(IPC_PRIVATE, 0666 | IPC_CREAT);
    if (processq_id == -1) {
        perror("Error creating message queue");
        exit(EXIT_FAILURE);
    }
    sprintf(processq_id_str, "%d", processq_id);
    initMemory();
    memory_log = fopen("memory.log", "w");
    if(!memory_log) {
        printf("Error opening memory.log");
        exit(EXIT_FAILURE);
    }
    fprintf(memory_log, "#At time x allocated y bytes for process z from i to j\n");
}

void receiveNewProcesses() {
    ProcessMessage msg;
    while (msgrcv(msgq_id, &msg, sizeof(ProcessMessage), 0, IPC_NOWAIT | MSG_NOERROR) != -1) {
        if (msg.mtype == 2) {
            end_signal_received = 1;
            break;
        }

        int alloc_size = roundUpPowerOf2(msg.process.memsize);
        int mem_start = allocateMemory(msg.process.memsize, msg.process.id);
        if (mem_start == -1) {
            printf("Memory full: Process %d added to waiting queue\n", msg.process.id);
            PCB *waiting_process = malloc(sizeof(PCB));
            *waiting_process = (PCB){
                .id = msg.process.id,
                .arrival_time = msg.process.arrival_time,
                .total_time = msg.process.running_time,
                .remaining_time = msg.process.running_time,
                .priority = msg.process.priority,
                .state = 0, // Not ready yet, memory not allocated
                .wait_time = 0,
                .finish_time = 0,
                .pid = -1,
                .memsize = msg.process.memsize,
            };
            memory_waiting_queue[memory_waiting_count++] = waiting_process;
            continue;
        }

        processes[process_count] = (PCB){
            .id = msg.process.id,
            .arrival_time = msg.process.arrival_time,
            .total_time = msg.process.running_time,
            .remaining_time = msg.process.running_time,
            .priority = msg.process.priority,
            .state = 1, // Ready
            .wait_time = 0,
            .finish_time = 0,
            .pid = -1,
            .memsize = msg.process.memsize,
        };
        process_count++;
    }
}


void Counter() {
    for (int i = 0; i < process_count; i++) {
        if (processes[i].state == 1) {
            processes[i].wait_time++;
        }
    }
    if(current_process) current_process->remaining_time--;   
}


void scheduleProcesses() {
    int active_processes = 0;
    
    printf("Scheduler starting main loop\n");
    
    while (1) {
        current_time = getClk();
        printf("\n=== Time %d ===\n", current_time);
        
        // 1. Check for new processes
        if(!end_signal_received){
        receiveNewProcesses();
        }
        tryAllocateWaitingProcesses(); // Try to allocate memory for waiting processes
        // 2. Count waiting and remaining time
        Counter();

        // 3. Handle process terminations
        handleTermination();
        
        // 4. Count active processes
        active_processes = 0;
        for (int i = 0; i < process_count; i++) {
            if (processes[i].state != 3) { // Not finished
                active_processes++;
            }
        }
        
        // Exit condition: no active processes AND end signal received
        if (active_processes <= 0 && end_signal_received) {
            printf("No active processes and end signal received - exiting\n");
            break;
        }
        
        // 5. Run scheduler if we have active processes
        if (active_processes > 0) {
            printf("%d active processes - running scheduler\n", active_processes);
            if (strcmp(algorithm, "HPF") == 0) HPF_Scheduler();
            else if (strcmp(algorithm, "SRTN") == 0) SRTN_Scheduler();
            else if (strcmp(algorithm, "RR") == 0) RR_Scheduler();
        } else {
            printf("Waiting for processes...\n");
        }
        while(current_time == getClk()); //wait till next clock tick
    }
}
void HPF_Scheduler() {
    int highest_priority = 11;
    int selected_index = -1;
    
    if(running_pid != -1) return;
    // Only consider processes that have arrived (state == 1)
    for (int i = 0; i < process_count; i++) {
        if (processes[i].state == 1 && processes[i].priority < highest_priority) {
            highest_priority = processes[i].priority;
            selected_index = i;
        }
    }
    
    if (selected_index == -1) return;
    
    startProcess(&processes[selected_index]);
}

void SRTN_Scheduler()
{
    int shortest_time = INT_MAX;
    int selected_index = -1;
    
    for (int i = 0; i < process_count; i++) {
        if (processes[i].state == 1 && processes[i].remaining_time < shortest_time) {
            shortest_time = processes[i].remaining_time;
            selected_index = i;
        }
    }
    
    if (selected_index == -1) return;
    
    if (running_pid != -1) {
            if (current_process->remaining_time > shortest_time) {
                stopProcess(current_process);
            }
    }
    
    if (running_pid == -1) {
        startProcess(&processes[selected_index]);
    }
}

void RR_Scheduler()
{
    int last_index = -1;
    
    if (running_pid == -1) {
        for (int i = 0; i < process_count; i++) {
            if (processes[i].state == 1) {
                startProcess(&processes[i]);
                return;
            }
        }
        return;
    }
    
    for (int i = 0; i < process_count; i++) {
        if (processes[i].pid == running_pid) {
            if ((current_time - processes[i].start_time) >= quantum) {
                last_index = i;
                break;
            } else {
                return;
            }
        }
    }
    
    for (int i = (last_index + 1) % process_count; i != last_index; i = (i + 1) % process_count) {
        if (processes[i].state == 1) {
            stopProcess(&processes[last_index]);
            startProcess(&processes[i]);
            return;
        }
    }
}


void startProcess(PCB *process) {
    if (process->state == 2) return;

    current_process = process;
    if (process->pid != -1) {
        kill(process->pid, SIGCONT);
        printf("Process %d resumed\n", process->id);
        process->state = 2;
        process->start_time = current_time;
        running_pid = process->pid;
        logProcessState(current_time, process->id, "resumed", process->arrival_time, process->total_time, process->remaining_time, process->wait_time);
        return;
    }

    pid_t pid = fork();
    if (pid == 0) {
        char id_str[10], time_str[10], priority_str[10];
        sprintf(id_str, "%d", process->id);
        sprintf(time_str, "%d", process->total_time);
        sprintf(priority_str, "%d", process->priority);
        execl("./process.out", "process.out", id_str, time_str, priority_str, processq_id_str, NULL);
        perror("Error starting process");
        exit(EXIT_FAILURE);
    } else if (pid > 0) {
        process->pid = pid;
        process->start_time = current_time;
        process->state = 2;
        running_pid = pid;
        logProcessState(current_time, process->id, "started", process->arrival_time, process->total_time, process->remaining_time, process->wait_time);
    }
}


void stopProcess(PCB *process)
{
    if (process->state != 2) return;
    current_process = NULL;

    kill(process->pid, SIGSTOP);
    process->state = 1;
    running_pid = -1;
    printf("Process %d stopped\n", process->id);
    logProcessState(current_time, process->id, "stopped", 
                   process->arrival_time, process->total_time, 
                   process->remaining_time, process->wait_time);
}

void handleTermination()
{
    TerminationMessage msg;
    
    while (msgrcv(processq_id, &msg, sizeof(TerminationMessage), 0, IPC_NOWAIT) != -1) {
            for (int i = 0; i < process_count; i++) {
                if (processes[i].id == msg.pid) {
                    processes[i].finish_time = msg.finish_time;
                    finishProcess(&processes[i]);
                    break;
                }
            }
    }
}

void finishProcess(PCB *process) {
    int allocated_size = roundUpPowerOf2(process->memsize);
    // Use findMemoryBlock to get the correct memory block for the process.
    MemoryBlock* block = findMemoryBlock(memory_root, process->id);
    if (block != NULL) {
        // Now you can free the memory properly
        block->is_free = 1;
        block->process_id = -1;
        logMemoryOperation(current_time, "freed", process->memsize, process->id, block->start, block->start + allocated_size - 1);
    } else {
        printf("Error: Could not find memory block for process %d\n", process->id);
    }
    current_process = NULL;
    process->state = 3;
    process->remaining_time = 0;
    running_pid = -1;
    printf("Process %d finished\n", process->id);
    logProcessState(current_time, process->id, "finished", process->arrival_time, process->total_time, 0, process->wait_time);
}



void logProcessState(int time, int pid, const char* state, int arrival, int total, int remain, int wait)
{
    fprintf(logFile, "At time %d process %d %s arr %d total %d remain %d wait %d", 
            time, pid, state, arrival, total, remain, wait);
    
    if (strcmp(state, "finished") == 0) {
        int TA = time - arrival;
        float WTA = (float)TA / total;
        fprintf(logFile, " TA %d WTA %.2f", TA, WTA);
    }
    
    fprintf(logFile, "\n");
    fflush(logFile);
}

void calculatePerformanceMetrics()
{
    int total_cpu_time = 0;
    float total_wta = 0;
    float total_wait = 0;
    int finish_time = current_time;
    
    for (int i = 0; i < process_count; i++) {
        total_cpu_time += processes[i].total_time;
        int ta = processes[i].finish_time - processes[i].arrival_time;
        if(processes[i].total_time) total_wta += (float)ta / processes[i].total_time;
        total_wait += processes[i].wait_time;
    }
    
    float cpu_util = (float)total_cpu_time / finish_time * 100;
    float avg_wta = total_wta / process_count;
    float avg_wait = total_wait / process_count;
    
    float sum_sq_diff = 0;
    float wta;
    for (int i = 0; i < process_count; i++) {
        int ta = processes[i].finish_time - processes[i].arrival_time;
        if(processes[i].total_time){ 
            wta = (float)ta / processes[i].total_time;
        } else wta = 0;
        sum_sq_diff += (wta - avg_wta) * (wta - avg_wta);
    }
    float std_wta = sqrt(sum_sq_diff / process_count);
    
    fprintf(perfFile, "CPU utilization = %.2f%%\n", cpu_util);
    fprintf(perfFile, "Avg WTA = %.2f\n", avg_wta);
    fprintf(perfFile, "Avg Waiting = %.2f\n", avg_wait);
    fprintf(perfFile, "Std WTA = %.2f\n", std_wta);
    fclose(perfFile);
}

void cleanup()
{
    if (logFile) fclose(logFile);
    if(memory_log) fclose(memory_log);

    if (msgctl(processq_id, IPC_RMID, NULL) == -1) {
        perror("Error removing message queue");
    }
    for (int i = 0; i < memory_waiting_count; i++) {
    free(memory_waiting_queue[i]);
}

    if (processes) free(processes);
    if(memory_root) freeMemoryTree(memory_root);
    destroyClk(false);
}

//MEMORY

int roundUpPowerOf2(int n) {
    if (n <= MIN_BLOCK_SIZE) return MIN_BLOCK_SIZE;
    int power = MIN_BLOCK_SIZE;
    while (power < n) power <<= 1;
    return power;
}

MemoryBlock* findMemoryBlock(MemoryBlock* block, int process_id) {
    if (!block) return NULL;  // If the block is NULL, return NULL.

    // If this block is allocated to the given process ID, return it.
    if (block->process_id == process_id) {
        return block;
    }

    // Recursively search in the left and right subtrees.
    MemoryBlock* found_in_left = findMemoryBlock(block->left, process_id);
    if (found_in_left) return found_in_left;
    
    return findMemoryBlock(block->right, process_id);  // Search the right subtree.
}


void initMemory() {
    memory_root = malloc(sizeof(MemoryBlock));
    *memory_root = (MemoryBlock){.start = 0, .size = TOTAL_MEMORY, .is_free = 1, .process_id = -1, .left = NULL, .right = NULL};
}



MemoryBlock* allocateRecursive(MemoryBlock* block, int size, int process_id) {
    if (!block || !block->is_free || block->size < size) return NULL;

    if (block->size == size && block->is_free && !block->left && !block->right) {
        block->is_free = 0;
        block->process_id = process_id;
        return block;
    }

    if (!block->left && !block->right) {
        int half = block->size / 2;
        block->left = malloc(sizeof(MemoryBlock));
        block->right = malloc(sizeof(MemoryBlock));
        *block->left = (MemoryBlock){.start = block->start, .size = half, .is_free = 1, .process_id = -1};
        *block->right = (MemoryBlock){.start = block->start + half, .size = half, .is_free = 1, .process_id = -1};
    }

    MemoryBlock* res = allocateRecursive(block->left, size, process_id);
    if (res) return res;
    return allocateRecursive(block->right, size, process_id);
}

int allocateMemory(int s, int process_id) {
    int size = roundUpPowerOf2(s);
    MemoryBlock* allocated = allocateRecursive(memory_root, size, process_id);
    if (allocated) {
        int start = allocated->start;  // Start address of the allocated memory block
        int end = start + size - 1;  // End address of the allocated memory block
        logMemoryOperation(current_time, "allocated", s, process_id, start, end);  // Log the memory allocation
        return start;  // Return the start address
    } else {
        return -1;  // Memory allocation failed
    }
}

void tryAllocateWaitingProcesses() {
    for (int i = 0; i < memory_waiting_count; ) {
        PCB* process = memory_waiting_queue[i];
        int mem_start = allocateMemory(process->memsize, process->id);
        if (mem_start != -1) {
            // Memory is available now, add to main process list
            printf("Memory freed: Process %d moved from waiting queue\n", process->id);
            process->state = 1; // Ready
            processes[process_count++] = *process;
            free(process);

            // Shift remaining elements in queue
            for (int j = i; j < memory_waiting_count - 1; j++) {
                memory_waiting_queue[j] = memory_waiting_queue[j + 1];
            }
            memory_waiting_count--;
        } else {
            i++; // Try next one
        }
    }
}

int freeRecursive(MemoryBlock* block, int process_id) {
    if (!block) return 0;
    if (block->process_id == process_id) {
        block->is_free = 1;
        block->process_id = -1;
        return 1;
    }
    int left = freeRecursive(block->left, process_id);
    int right = freeRecursive(block->right, process_id);

    if (block->left && block->right && block->left->is_free && block->right->is_free) {
        free(block->left);
        free(block->right);
        block->left = block->right = NULL;
        block->is_free = 1;
    }
    return left || right;
}

void freeMemory(int process_id) {
    freeRecursive(memory_root, process_id);
}

void freeMemoryTree(MemoryBlock* node) {
    if (!node) return;
    freeMemoryTree(node->left);
    freeMemoryTree(node->right);
    free(node);
}

void logMemoryOperation(int time, const char* operation, int size, int process_id, int start, int end) {
    fprintf(memory_log, "At time %d %s %d bytes for process %d from %d to %d\n",
            time, operation, size, process_id, start, end);
    fflush(memory_log);
}
