Part A: Impairment & Stateful Reconnection Testing

    CML Link Condition Parameters:
        Screenshot of the active CML Link Condition properties on Gi0/3 (or client link) confirming 100ms–250ms latency, 20ms jitter, and 5–10% packet drop.
    Wireshark Link Degradation Analysis:
        Annotated screenshots from sprint_5_degraded_network.pcap isolating:
            TCP Retransmissions (tcp.analysis.retransmission).
            TCP Duplicate ACKs (tcp.analysis.duplicate_ack) and out-of-order delivery.
            Timeouts and RTT delays during message exchanges.
    Stateful Reconnection Console Logs:
        Client and server terminal console outputs capturing an abrupt disconnection (ConnectionResetError / BrokenPipeError).
        Server console logs confirming game state preservation in memory during the grace period.
        Client reconnection output showing successful state resumption (STATE_RESUME) without loss of player score, turn order, or board progress.

Part B: Architectural Choices & Project Retrospective

    Architectural Model Selection (Threads vs. Selectors):
        Detailed technical rationale for your concurrency model choice (threading vs. select / selectors).
        Evaluation of trade-offs: resource overhead, context switching, synchronization primitives (mutex locks, queues), state isolation, and scalability.
    Library Choices & Rationale:
        Comprehensive table of Python standard libraries utilized (socket, argparse, threading, selectors, json, sys, etc.).
        Explanation of why each library was selected and how it supports your custom protocol and application requirements.
    Project Retrospective:
        What Went Right: Highlights of successful design decisions, protocol schema clarity, network deployment, and resilience mechanisms.
        What Could Be Improved: Honest self-reflection on implementation roadblocks encountered, alternative designs considered, potential performance optimizations, and features for future refinement.
