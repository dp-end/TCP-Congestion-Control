CSE 320 — Computer Networks
TCP Congestion Control Algorithms Comparison
Selected Algorithm: TCP NewReno

Student IDs:
20230808618 + 20220808014 = 40451616632
40451616632 % 3 = 2
Therefore the required algorithm is TCP NewReno.

1. Project Goal
---------------
This program is a single C executable that simulates sender-side TCP congestion control.
It demonstrates:
- Slow Start
- Congestion Avoidance
- Fast Retransmit
- Fast Recovery
- TCP NewReno partial ACK handling
- Timeout-based packet loss
- Triple-duplicate ACK packet loss
- Step-by-step cwnd and ssthresh evolution

The project also loads the six-node topology A, B, C, D, E, F from the .conf files and prints
the routing table for the selected node. SEND events simulate message forwarding over the
shortest-cost path.

2. Files
--------
node.c
node.h
A.conf
B.conf
C.conf
D.conf
E.conf
F.conf
example_events.txt
duplicate_ack_test.txt
timeout_test.txt
newreno_partial_ack_test.txt
routing_A_to_D_test.txt
routing_F_to_E_test.txt

3. Compile
----------
Linux / macOS:

gcc node.c -o node

Windows with MinGW:

gcc node.c -o node.exe

4. Run Format
-------------
./node <config_file> <algorithm> <event_file> [topology_directory]

Algorithms:
- tahoe
- reno
- newreno

The required algorithm for this group is newreno.

5. Required NewReno Runs
------------------------
Run timeout loss scenario:

./node A.conf newreno timeout_test.txt

Run triple duplicate ACK scenario:

./node A.conf newreno duplicate_ack_test.txt

Run NewReno partial ACK scenario:

./node A.conf newreno newreno_partial_ack_test.txt

Run mixed scenario:

./node A.conf newreno example_events.txt

6. Algorithm Comparison Runs for Demonstration Video
----------------------------------------------------
The PDF asks the demo video to show execution of at least two algorithms. Use the same event
file to show how they react differently.

Tahoe comparison:

./node A.conf tahoe duplicate_ack_test.txt

Reno comparison:

./node A.conf reno duplicate_ack_test.txt

NewReno comparison:

./node A.conf newreno duplicate_ack_test.txt

Important difference:
- Tahoe resets cwnd to 1 MSS after three duplicate ACKs.
- Reno enters Fast Recovery, then exits when the next ACK arrives.
- NewReno enters Fast Recovery and treats partial ACKs as a signal to retransmit the next
  missing packet while staying in Fast Recovery.

7. Routing Tests
----------------
From node A to node D:

./node A.conf newreno routing_A_to_D_test.txt

Expected forwarding path:
[A] Destination D, next hop B
[B] Forwarding message from A to D, next hop D
[D] Received message from A: hello_from_A_to_D

From node F to node E:

./node F.conf newreno routing_F_to_E_test.txt

Expected forwarding path:
[F] Destination E, next hop A
[A] Forwarding message from F to E, next hop B
[B] Forwarding message from F to E, next hop E
[E] Received message from F: hello_from_F_to_E

8. Event File Format
--------------------
ACK <number>
DUPACK <number>
TIMEOUT
SEND <destination_node> <message>

Example:
ACK 1
ACK 2
DUPACK 2
DUPACK 2
DUPACK 2
ACK 3
TIMEOUT
SEND D hello_from_A_to_D

9. What the Program Prints
--------------------------
- node ID and port
- node neighbors
- routing table for the selected node
- selected congestion control algorithm
- cwnd and ssthresh evolution
- current congestion-control state
- explanations for ACK, DUPACK, TIMEOUT, partial ACK, Fast Recovery
- experimental summary: throughput estimate, max cwnd, timeout losses,
  triple-duplicate losses, fast retransmits, partial ACK count, and recovery duration

10. Suggested Demo Video Plan
-----------------------------
1. Show the student ID calculation and explain that the selected algorithm is TCP NewReno.
2. Compile with gcc node.c -o node.
3. Run ./node A.conf newreno newreno_partial_ack_test.txt.
4. Explain Slow Start, triple duplicate ACK, Fast Retransmit, Fast Recovery, partial ACKs,
   and full ACK exit.
5. Run ./node A.conf newreno timeout_test.txt and explain cwnd reset to 1 MSS.
6. Run ./node A.conf tahoe duplicate_ack_test.txt and ./node A.conf reno duplicate_ack_test.txt
   to compare at least two algorithms.
7. Run routing tests to show A -> D uses A -> B -> D, not direct A -> D.
