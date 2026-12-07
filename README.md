# Terminal Tower

<!-- Comprehensive entrypoint: project description, requirements, setup/execution instructions, CLI flags, repository layout. -->

The multiplayer platformer game, you can play in your terminal!

Running the game requires a server and two clients, which can be run on the same machine or on different machines. The server and clients communicate over a network using a custom protocol built on top of UDP.

```mermaid
flowchart LR
    A[Subnet A - Client 1\n192.168.10.0/24\nGi0/1: 192.168.10.1]
    B[Subnet B - Client 2\n192.168.11.0/24\nGi0/2: 192.168.11.1]
    C[Router - R1\nGateway, DHCP and DNS Server]
    D[Subnet C - Server\n192.168.20.0/24\nStatic IP: 192.168.20.100]
    A <-->|Eth0 - Gi0/1| C
    B <-->|Eth0 - Gi0/2| C
    C <-->|Gi0/3 - Eth0| D
```

First, make sure you have the required dependencies installed. You will need a C compiler (like `gcc`), and `make`. Once the game is built, you can start the server and clients in separate terminal windows. The server should be started first, followed by the two clients.

```bash
# Build the game
make

# Start the server
./server -p <port>

# Start the first client
./client -i <server_ip> -p <server_port>

# Start the second client
./client -i <server_ip> -p <server_port>
```

AI usage in this project was orchestrated through the GitHub Copilot harness in Visual Studio Code, and configured to use the guidlines in the `AGENTS.md` file.
