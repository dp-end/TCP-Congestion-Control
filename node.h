#ifndef NODE_H
#define NODE_H

#define MAX_NEIGHBORS 16
#define MAX_LINE 512
#define MAX_NODES 6
#define INF_COST 1000000000

typedef enum {
    ALG_TAHOE = 0,
    ALG_RENO,
    ALG_NEWRENO,
    ALG_UNKNOWN
} Algorithm;

typedef enum {
    SLOW_START = 0,
    CONGESTION_AVOIDANCE,
    FAST_RECOVERY
} CCState;

typedef enum {
    EVENT_ACK = 0,
    EVENT_DUPACK,
    EVENT_TIMEOUT,
    EVENT_SEND,
    EVENT_UNKNOWN
} EventType;

typedef struct {
    EventType type;
    int ack_no;
    char destination;
    char message[MAX_LINE];
} PacketEvent;

typedef struct {
    char id;
    char ip[64];
    int port;
    int cost;
} Neighbor;

typedef struct {
    char node_id;
    int port;
    Neighbor neighbors[MAX_NEIGHBORS];
    int neighbor_count;
    int loaded;
} NodeConfig;

typedef struct {
    NodeConfig nodes[MAX_NODES];
    int node_count;
} Network;

typedef struct {
    Algorithm algorithm;
    CCState state;
    double cwnd;
    double ssthresh;
    int dup_ack_count;
    int round;

    /* NewReno/Reno fast-recovery bookkeeping */
    int highest_ack;
    int recover_ack;
    int recovery_start_round;

    /* Experimental-analysis counters */
    int new_ack_segments;
    int timeout_losses;
    int triple_duplicate_losses;
    int fast_retransmits;
    int partial_acks;
    int total_recovery_rounds;
    double max_cwnd;
} TCPState;

int load_config(const char *filename, NodeConfig *config);
int load_topology(const char *directory, Network *network);

Algorithm parse_algorithm(const char *name);
const char *algorithm_name(Algorithm algorithm);
const char *state_name(CCState state);

void init_tcp(TCPState *tcp, Algorithm algorithm);
void on_ack(TCPState *tcp, int ack_no);
void on_duplicate_ack(TCPState *tcp, int ack_no);
void on_timeout(TCPState *tcp);
void print_experimental_summary(const TCPState *tcp);

void print_config(const NodeConfig *config);
void print_routing_table(const Network *network, char source);
void simulate_send(const Network *network, char source, char destination, const char *message);

#endif
