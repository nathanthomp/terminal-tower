# Sprint 5 Report

## Impairment & Stateful Reconnection Testing

![Link Impairments](images/link-conditions.png)

*Figure 1: Cisco Modeling Lab link conditions on the link between the router (NT-R0) on interface Gi0/3 and the server (NT-SERVER) on interface eth0. The link conditions used for this lab and gameplay implemetation are a latency of 100ms, jitter of 20ms, and a packet drop rate of 15%.*

With the use of a custom UDP protocol, I was not able to capture the TCP retransmission, duplicate ACKs, or out-of-order delivery. However, I did implement these features in my protocol, seen in the `protocol.h` file.

![Reconnection Logs](images/terminal-output.png)

*Figure 2: Console output from NT-SERVER during stateful reconnection. The console output shows that the player Nathan disconnected and forced the game to pause, which stores the game state in memory. Once the player Nathan reconnects, shown by the player Nathan having a differernt session ID, the game state is resumed.*

## Architectural Choices & Project Retrospective

In this project, I chose to use threads as it is an industry standard for concurrency in C. While this decision does come with some memory overhead, I felt that the benefits of using threads outweighed the costs. Threads are a very well documented and widely used so the support for them is very good. I also felt that using threads would allow me to isolate the state of each player in the game, which was a requirement for this project. I used sychronization primitives such as mutex locks and queues to ensure that the state of each player was isolated and that there were no race conditions. I also felt that using threads would allow me to scale the game to support more players in the future.

For this project, I chose to limit the amount of libraries used to only the standard c libraries, with the addition of pthreads for threading and termios for terminal input handling. I decided to use pthreads for threading because it is a very well documented and widely used library for threading in C. I also decided to use termios for terminal input handling because, after attempting to create my own input handling system that could handle non-blocking input, I realized that it was a lot more difficult than I had anticipated. After doing some research, I found that termios was the solution to platform independent non-blocking IO, which was a requirement for my game.

Throughout this project, I felt like a lot of things went right, but there are many things that I would change if I were to create my own custom protocol again. I feel like I learned so much through the design and initial struggle of implementing socket programming in C and I was really excited to finally implement it. The protocol design was a lot of fun to implement, but there are some things that I didnt like about the design. I felt that the protocol was a little too verbose, and I would have liked to have seen a more compact design. I also felt that the protocol was a little too rigid, and I would have liked to have seen a more flexible design. Overall, I felt that the protocol was a good starting point, but there are definitely some areas that could be improved upon.

I believe that this project will live on after the course is over, and I would like to continue to work on it in my free time. The game design of this game has a fun and unique concept, but I would have to create a graphical user interface for it to be more playable. Overall, I feel that this project has been a great learning experience, and I am excited to continue to work on it in the future.