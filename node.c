#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "node.h"

static int node_index(char id) {
    id = (char)toupper((unsigned char)id);
    if (id < 'A' || id > 'F') return -1;
    return id - 'A';
}

static char index_node(int index) {
    return (char)('A' + index);
}


static int cwnd_to_segments(double cwnd) {
    int whole = (int)cwnd;
    if ((double)whole < cwnd) whole++;
    if (whole < 1) whole = 1;
    return whole;
}

static void update_max_cwnd(TCPState *tcp) {
    if (tcp->cwnd > tcp->max_cwnd) {
        tcp->max_cwnd = tcp->cwnd;
    }
}

static int same_text(const char *a, const char *b) {
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static void trim_newline(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) {
        s[n - 1] = '\0';
        n--;
    }
}

static void get_directory_from_path(const char *path, char *directory, size_t size) {
    const char *slash1 = strrchr(path, '/');
    const char *slash2 = strrchr(path, '\\');
    const char *slash = slash1;

    if (slash2 && (!slash1 || slash2 > slash1)) {
        slash = slash2;
    }

    if (!slash) {
        snprintf(directory, size, ".");
        return;
    }

    size_t len = (size_t)(slash - path);
    if (len == 0) len = 1;
    if (len >= size) len = size - 1;

    strncpy(directory, path, len);
    directory[len] = '\0';
}

Algorithm parse_algorithm(const char *name) {
    if (same_text(name, "tahoe")) return ALG_TAHOE;
    if (same_text(name, "reno")) return ALG_RENO;
    if (same_text(name, "newreno")) return ALG_NEWRENO;
    return ALG_UNKNOWN;
}

const char *algorithm_name(Algorithm algorithm) {
    switch (algorithm) {
        case ALG_TAHOE: return "TCP Tahoe";
        case ALG_RENO: return "TCP Reno";
        case ALG_NEWRENO: return "TCP NewReno";
        default: return "Unknown";
    }
}

const char *state_name(CCState state) {
    switch (state) {
        case SLOW_START: return "Slow Start";
        case CONGESTION_AVOIDANCE: return "Congestion Avoidance";
        case FAST_RECOVERY: return "Fast Recovery";
        default: return "Unknown";
    }
}

int load_config(const char *filename, NodeConfig *config) {
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        return 0;
    }

    char line[MAX_LINE];
    memset(config, 0, sizeof(NodeConfig));
    config->neighbor_count = 0;
    config->loaded = 1;

    /* First non-comment line: NodeID Port */
    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }

        if (sscanf(line, " %c %d", &config->node_id, &config->port) == 2) {
            config->node_id = (char)toupper((unsigned char)config->node_id);
            break;
        }
    }

    /* Remaining non-comment lines: NeighborID IP Port Cost */
    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }

        if (config->neighbor_count >= MAX_NEIGHBORS) {
            printf("Too many neighbors. Increase MAX_NEIGHBORS.\n");
            fclose(fp);
            return 0;
        }

        Neighbor *n = &config->neighbors[config->neighbor_count];

        if (sscanf(line, " %c %63s %d %d", &n->id, n->ip, &n->port, &n->cost) == 4) {
            n->id = (char)toupper((unsigned char)n->id);
            config->neighbor_count++;
        }
    }

    fclose(fp);
    return 1;
}

int load_topology(const char *directory, Network *network) {
    char path[256];
    int loaded_count = 0;
    memset(network, 0, sizeof(Network));

    for (int i = 0; i < MAX_NODES; i++) {
        snprintf(path, sizeof(path), "%s/%c.conf", directory, index_node(i));
        if (load_config(path, &network->nodes[i])) {
            loaded_count++;
        } else {
            network->nodes[i].node_id = index_node(i);
            network->nodes[i].loaded = 0;
        }
    }

    network->node_count = loaded_count;
    return loaded_count > 0;
}

void init_tcp(TCPState *tcp, Algorithm algorithm) {
    memset(tcp, 0, sizeof(TCPState));
    tcp->algorithm = algorithm;
    tcp->state = SLOW_START;
    tcp->cwnd = 1.0;
    tcp->ssthresh = 16.0;
    tcp->dup_ack_count = 0;
    tcp->round = 0;
    tcp->highest_ack = 0;
    tcp->recover_ack = 0;
    tcp->recovery_start_round = 0;
    tcp->max_cwnd = tcp->cwnd;
}

static void print_tcp_status(TCPState *tcp, const char *event, int ack_no, const char *note) {
    update_max_cwnd(tcp);
    printf("%5d | %-10s | ACK=%-4d | cwnd=%6.2f | ssthresh=%6.2f | %-22s | %s\n",
           tcp->round,
           event,
           ack_no,
           tcp->cwnd,
           tcp->ssthresh,
           state_name(tcp->state),
           note);
}

static void finish_fast_recovery(TCPState *tcp) {
    if (tcp->state == FAST_RECOVERY && tcp->recovery_start_round > 0) {
        tcp->total_recovery_rounds += tcp->round - tcp->recovery_start_round;
    }
    tcp->recovery_start_round = 0;
    tcp->recover_ack = 0;
}

void on_ack(TCPState *tcp, int ack_no) {
    tcp->round++;

    if (ack_no > tcp->highest_ack) {
        tcp->new_ack_segments += ack_no - tcp->highest_ack;
        tcp->highest_ack = ack_no;
    }

    if (tcp->state == FAST_RECOVERY) {
        if (tcp->algorithm == ALG_NEWRENO) {
            if (ack_no < tcp->recover_ack) {
                /* NewReno behavior: partial ACK means some, but not all, lost data was recovered. */
                tcp->partial_acks++;
                tcp->fast_retransmits++;
                tcp->dup_ack_count = 0;
                tcp->cwnd = tcp->ssthresh + 3.0;
                print_tcp_status(tcp, "ACK", ack_no,
                                 "NewReno partial ACK; retransmit next missing packet; stay in Fast Recovery");
                return;
            }

            finish_fast_recovery(tcp);
            tcp->cwnd = tcp->ssthresh;
            tcp->state = CONGESTION_AVOIDANCE;
            tcp->dup_ack_count = 0;
            print_tcp_status(tcp, "ACK", ack_no,
                             "NewReno full ACK; exit Fast Recovery");
            return;
        }

        /* Reno exits Fast Recovery when it receives the next ACK. */
        finish_fast_recovery(tcp);
        tcp->cwnd = tcp->ssthresh;
        tcp->state = CONGESTION_AVOIDANCE;
        tcp->dup_ack_count = 0;
        print_tcp_status(tcp, "ACK", ack_no,
                         "Reno ACK; exit Fast Recovery");
        return;
    }

    tcp->dup_ack_count = 0;

    if (tcp->state == SLOW_START) {
        tcp->cwnd += 1.0;

        if (tcp->cwnd >= tcp->ssthresh) {
            tcp->state = CONGESTION_AVOIDANCE;
        }

        print_tcp_status(tcp, "ACK", ack_no,
                         "new ACK received; Slow Start increases cwnd by 1 MSS");
    }
    else if (tcp->state == CONGESTION_AVOIDANCE) {
        tcp->cwnd += 1.0 / tcp->cwnd;
        print_tcp_status(tcp, "ACK", ack_no,
                         "new ACK received; additive increase cwnd += 1/cwnd");
    }
}

void on_duplicate_ack(TCPState *tcp, int ack_no) {
    tcp->round++;
    tcp->dup_ack_count++;

    if (tcp->state == FAST_RECOVERY && tcp->algorithm != ALG_TAHOE && tcp->dup_ack_count > 3) {
        tcp->cwnd += 1.0;
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "additional duplicate ACK in Fast Recovery; inflate cwnd by 1 MSS");
        return;
    }

    if (tcp->dup_ack_count < 3) {
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "duplicate ACK received; waiting for 3 duplicate ACKs");
        return;
    }

    if (tcp->dup_ack_count > 3) {
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "additional duplicate ACK after loss reaction");
        return;
    }

    /* Exactly three duplicate ACKs indicate likely packet loss. */
    double old_cwnd = tcp->cwnd;
    tcp->ssthresh = old_cwnd / 2.0;
    if (tcp->ssthresh < 2.0) {
        tcp->ssthresh = 2.0;
    }

    tcp->triple_duplicate_losses++;
    tcp->fast_retransmits++;

    if (tcp->algorithm == ALG_TAHOE) {
        tcp->cwnd = 1.0;
        tcp->state = SLOW_START;
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "3 duplicate ACKs; Tahoe fast retransmit then resets cwnd to 1 MSS");
    }
    else if (tcp->algorithm == ALG_RENO) {
        tcp->recover_ack = ack_no + cwnd_to_segments(old_cwnd);
        tcp->cwnd = tcp->ssthresh + 3.0;
        tcp->state = FAST_RECOVERY;
        tcp->recovery_start_round = tcp->round;
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "3 duplicate ACKs; Reno enters Fast Recovery without full restart");
    }
    else if (tcp->algorithm == ALG_NEWRENO) {
        tcp->recover_ack = ack_no + cwnd_to_segments(old_cwnd);
        tcp->cwnd = tcp->ssthresh + 3.0;
        tcp->state = FAST_RECOVERY;
        tcp->recovery_start_round = tcp->round;
        print_tcp_status(tcp, "DUPACK", ack_no,
                         "3 duplicate ACKs; NewReno enters Fast Recovery and records recovery point");
    }
}

void on_timeout(TCPState *tcp) {
    tcp->round++;

    if (tcp->state == FAST_RECOVERY) {
        finish_fast_recovery(tcp);
    }

    tcp->ssthresh = tcp->cwnd / 2.0;
    if (tcp->ssthresh < 2.0) {
        tcp->ssthresh = 2.0;
    }

    tcp->cwnd = 1.0;
    tcp->dup_ack_count = 0;
    tcp->recover_ack = 0;
    tcp->timeout_losses++;
    tcp->state = SLOW_START;

    print_tcp_status(tcp, "TIMEOUT", 0,
                     "timeout loss; cwnd reset to 1 MSS and state returns to Slow Start");
}

void print_experimental_summary(const TCPState *tcp) {
    double throughput = 0.0;
    if (tcp->round > 0) {
        throughput = (double)tcp->new_ack_segments / (double)tcp->round;
    }

    printf("\nExperimental summary\n");
    printf("--------------------\n");
    printf("Algorithm               : %s\n", algorithm_name(tcp->algorithm));
    printf("Total rounds/events      : %d\n", tcp->round);
    printf("New ACKed segments       : %d\n", tcp->new_ack_segments);
    printf("Estimated throughput     : %.3f ACKed segments per event\n", throughput);
    printf("Maximum cwnd             : %.2f MSS\n", tcp->max_cwnd);
    printf("Final cwnd               : %.2f MSS\n", tcp->cwnd);
    printf("Final ssthresh           : %.2f MSS\n", tcp->ssthresh);
    printf("Timeout losses           : %d\n", tcp->timeout_losses);
    printf("Triple-duplicate losses  : %d\n", tcp->triple_duplicate_losses);
    printf("Fast retransmits         : %d\n", tcp->fast_retransmits);
    printf("NewReno partial ACKs     : %d\n", tcp->partial_acks);
    printf("Fast Recovery duration   : %d event(s) until recovery exit\n", tcp->total_recovery_rounds);
}

void print_config(const NodeConfig *config) {
    printf("Node %c listening on port %d\n", config->node_id, config->port);
    printf("Neighbors:\n");

    for (int i = 0; i < config->neighbor_count; i++) {
        printf("  %c %s %d cost=%d\n",
               config->neighbors[i].id,
               config->neighbors[i].ip,
               config->neighbors[i].port,
               config->neighbors[i].cost);
    }
}

static int edge_cost(const Network *network, int from, int to) {
    if (from < 0 || from >= MAX_NODES || to < 0 || to >= MAX_NODES) return INF_COST;
    if (!network->nodes[from].loaded) return INF_COST;

    const NodeConfig *node = &network->nodes[from];
    char target = index_node(to);

    for (int i = 0; i < node->neighbor_count; i++) {
        if (node->neighbors[i].id == target) {
            return node->neighbors[i].cost;
        }
    }

    return INF_COST;
}

static void dijkstra(const Network *network, int source, int dist[MAX_NODES], int prev[MAX_NODES]) {
    int visited[MAX_NODES] = {0};

    for (int i = 0; i < MAX_NODES; i++) {
        dist[i] = INF_COST;
        prev[i] = -1;
    }

    dist[source] = 0;

    for (int step = 0; step < MAX_NODES; step++) {
        int u = -1;
        int best = INF_COST;

        for (int i = 0; i < MAX_NODES; i++) {
            if (!visited[i] && network->nodes[i].loaded && dist[i] < best) {
                best = dist[i];
                u = i;
            }
        }

        if (u == -1) break;
        visited[u] = 1;

        for (int v = 0; v < MAX_NODES; v++) {
            int cost = edge_cost(network, u, v);
            if (cost >= INF_COST) continue;

            if (dist[u] + cost < dist[v]) {
                dist[v] = dist[u] + cost;
                prev[v] = u;
            }
        }
    }
}

static int next_hop_from_prev(int source, int destination, const int prev[MAX_NODES]) {
    if (source == destination) return -1;
    if (prev[destination] == -1) return -1;

    int current = destination;
    while (prev[current] != -1 && prev[current] != source) {
        current = prev[current];
    }

    if (prev[current] == source) return current;
    return destination;
}

static void build_path_string(int source, int destination, const int prev[MAX_NODES], char *out, size_t size) {
    int stack[MAX_NODES];
    int count = 0;
    int current = destination;

    if (source == destination) {
        snprintf(out, size, "%c", index_node(source));
        return;
    }

    while (current != -1 && count < MAX_NODES) {
        stack[count++] = current;
        if (current == source) break;
        current = prev[current];
    }

    if (count == 0 || stack[count - 1] != source) {
        snprintf(out, size, "unreachable");
        return;
    }

    out[0] = '\0';
    for (int i = count - 1; i >= 0; i--) {
        char part[16];
        snprintf(part, sizeof(part), "%c", index_node(stack[i]));
        strncat(out, part, size - strlen(out) - 1);
        if (i > 0) {
            strncat(out, " -> ", size - strlen(out) - 1);
        }
    }
}

void print_routing_table(const Network *network, char source_id) {
    int source = node_index(source_id);
    int dist[MAX_NODES];
    int prev[MAX_NODES];

    if (source < 0 || !network->nodes[source].loaded) {
        printf("\nRouting table could not be printed: node %c was not loaded.\n", source_id);
        return;
    }

    dijkstra(network, source, dist, prev);

    printf("\nRouting table for node %c\n", index_node(source));
    printf("Destination  Next Hop  Cost  Path\n");
    printf("---------------------------------------------\n");

    for (int dest = 0; dest < MAX_NODES; dest++) {
        if (!network->nodes[dest].loaded) continue;

        char next_hop_text[8];
        char path[MAX_LINE];
        build_path_string(source, dest, prev, path, sizeof(path));

        if (dest == source) {
            snprintf(next_hop_text, sizeof(next_hop_text), "-");
            printf("%-11c  %-8s  %-4d  %s\n", index_node(dest), next_hop_text, 0, path);
        } else if (dist[dest] >= INF_COST) {
            snprintf(next_hop_text, sizeof(next_hop_text), "-");
            printf("%-11c  %-8s  %-4s  %s\n", index_node(dest), next_hop_text, "inf", "unreachable");
        } else {
            int next = next_hop_from_prev(source, dest, prev);
            snprintf(next_hop_text, sizeof(next_hop_text), "%c", index_node(next));
            printf("%-11c  %-8s  %-4d  %s\n", index_node(dest), next_hop_text, dist[dest], path);
        }
    }
}

void simulate_send(const Network *network, char source_id, char destination_id, const char *message) {
    int source = node_index(source_id);
    int destination = node_index(destination_id);
    int current = source;
    int hops = 0;

    if (source < 0 || destination < 0 || !network->nodes[source].loaded || !network->nodes[destination].loaded) {
        printf("SEND error: source or destination node was not loaded.\n");
        return;
    }

    while (current != destination && hops < MAX_NODES) {
        int dist[MAX_NODES];
        int prev[MAX_NODES];
        dijkstra(network, current, dist, prev);

        if (dist[destination] >= INF_COST) {
            printf("[%c] Destination %c is unreachable.\n", index_node(current), index_node(destination));
            return;
        }

        int next = next_hop_from_prev(current, destination, prev);
        if (next < 0) {
            printf("[%c] Could not determine next hop to %c.\n", index_node(current), index_node(destination));
            return;
        }

        if (current == source) {
            printf("[%c] Destination %c, next hop %c\n",
                   index_node(current), index_node(destination), index_node(next));
        } else {
            printf("[%c] Forwarding message from %c to %c, next hop %c\n",
                   index_node(current), index_node(source), index_node(destination), index_node(next));
        }

        current = next;
        hops++;
    }

    if (current == destination) {
        printf("[%c] Received message from %c: %s\n",
               index_node(destination), index_node(source), message);
    } else {
        printf("SEND error: forwarding loop detected.\n");
    }
}

static int parse_event_line(const char *line, PacketEvent *event) {
    char keyword[32];
    memset(event, 0, sizeof(PacketEvent));
    event->type = EVENT_UNKNOWN;

    if (sscanf(line, " %31s", keyword) != 1) {
        return 0;
    }

    if (keyword[0] == '#') return 0;

    if (same_text(keyword, "ACK")) {
        if (sscanf(line, " %*s %d", &event->ack_no) == 1) {
            event->type = EVENT_ACK;
            return 1;
        }
    }
    else if (same_text(keyword, "DUPACK")) {
        if (sscanf(line, " %*s %d", &event->ack_no) == 1) {
            event->type = EVENT_DUPACK;
            return 1;
        }
    }
    else if (same_text(keyword, "TIMEOUT")) {
        event->type = EVENT_TIMEOUT;
        return 1;
    }
    else if (same_text(keyword, "SEND")) {
        char destination;
        char message[MAX_LINE];
        if (sscanf(line, " %*s %c %511[^\n]", &destination, message) >= 1) {
            event->type = EVENT_SEND;
            event->destination = (char)toupper((unsigned char)destination);
            if (strlen(message) == 0) {
                snprintf(event->message, sizeof(event->message), "empty_message");
            } else {
                snprintf(event->message, sizeof(event->message), "%s", message);
                trim_newline(event->message);
            }
            return 1;
        }
    }

    return -1;
}

static int run_event_file(const char *event_file, TCPState *tcp, const Network *network, char source_node) {
    FILE *fp = fopen(event_file, "r");
    if (!fp) {
        printf("Could not open event file: %s\n", event_file);
        return 0;
    }

    char line[MAX_LINE];
    int header_printed = 0;

    printf("\nCongestion-control and routing trace\n");

    while (fgets(line, sizeof(line), fp)) {
        PacketEvent event;
        int parsed = parse_event_line(line, &event);

        if (parsed == 0) continue;
        if (parsed < 0) {
            printf("Unknown or malformed event line: %s", line);
            fclose(fp);
            return 0;
        }

        if (event.type == EVENT_SEND) {
            printf("\nRouting SEND event\n");
            simulate_send(network, source_node, event.destination, event.message);
            continue;
        }

        if (!header_printed) {
            printf("Round | Event      | ACK     | cwnd    | ssthresh | State                  | Explanation\n");
            printf("-----------------------------------------------------------------------------------------------------------\n");
            header_printed = 1;
        }

        if (event.type == EVENT_ACK) {
            on_ack(tcp, event.ack_no);
        }
        else if (event.type == EVENT_DUPACK) {
            on_duplicate_ack(tcp, event.ack_no);
        }
        else if (event.type == EVENT_TIMEOUT) {
            on_timeout(tcp);
        }
    }

    fclose(fp);
    return 1;
}

int main(int argc, char *argv[]) {
    NodeConfig config;
    TCPState tcp;
    Network network;
    char topology_dir[256];

    if (argc != 4 && argc != 5) {
        printf("Usage: ./node <config_file> <algorithm> <event_file> [topology_directory]\n");
        printf("Example: ./node A.conf newreno newreno_partial_ack_test.txt\n");
        printf("Algorithms: tahoe, reno, newreno\n");
        return 1;
    }

    Algorithm selected = parse_algorithm(argv[2]);
    if (selected == ALG_UNKNOWN) {
        printf("Invalid algorithm. Use: tahoe, reno, or newreno\n");
        return 1;
    }

    if (!load_config(argv[1], &config)) {
        printf("Could not load config file: %s\n", argv[1]);
        return 1;
    }

    if (argc == 5) {
        snprintf(topology_dir, sizeof(topology_dir), "%s", argv[4]);
    } else {
        get_directory_from_path(argv[1], topology_dir, sizeof(topology_dir));
    }

    if (!load_topology(topology_dir, &network)) {
        printf("Could not load topology files from directory: %s\n", topology_dir);
        return 1;
    }

    print_config(&config);
    print_routing_table(&network, config.node_id);

    init_tcp(&tcp, selected);

    printf("\nSelected congestion control algorithm: %s\n", algorithm_name(selected));
    printf("Initial cwnd=%.2f MSS, ssthresh=%.2f MSS\n", tcp.cwnd, tcp.ssthresh);

    if (!run_event_file(argv[3], &tcp, &network, config.node_id)) {
        return 1;
    }

    print_experimental_summary(&tcp);
    return 0;
}
