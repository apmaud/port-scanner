#include <asm-generic/errno.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <errno.h>
#include <sys/epoll.h>

#define MAX_INFLIGHT 500
#define MAX_EVENTS 500

int nonblocking(int sockfd)
{
  int flags = fcntl(sockfd, F_GETFL, 0); // get properties of the fd
  if (flags == -1) return -1;
  return fcntl(sockfd, F_SETFL, flags | O_NONBLOCK); // set O_NONBOCK to make connect return immediately
}

int start_connect(const char *ip, int port)
{
  int sockfd = socket(AF_INET, SOCK_STREAM, 0);
  if (sockfd == -1) return -1;

  if (nonblocking(sockfd) == -1)
  {
    close(sockfd);
    return -1;
  }

  struct sockaddr_in target;
  memset(&target, 0, sizeof(target));
  target.sin_family = AF_INET;
  target.sin_port = htons(port);
  inet_pton(AF_INET, ip, &target.sin_addr);

  int result = connect(sockfd, (struct sockaddr *)&target, sizeof(target));
  if (result == -1 && errno != EINPROGRESS)
  {
    close(sockfd);
    return -1;
  }

  return sockfd;
}

int main(int argc, char *argv[])
{
  if (argc != 4)
  {
    printf("Usage: %s <ip> <start_port> <end_port>", argv[0]);
    exit(1);
  }

  const char *targetip = argv[1];
  int nextport = atoi(argv[2]);
  int endport = atoi(argv[3]);

  int epfd = epoll_create1(0); // special fd with interest list of other FDs
  if (epfd == -1)
  {
    perror("epoll_create1");
    exit(1);
  }

  int inflight = 0; // how many currently being connected
  struct epoll_event events[MAX_EVENTS];

  int fdtoport[65536] = {0}; // an array indexed by FD numbers, points to what port the FD index is pointing to
  

  while (nextport <= endport || inflight > 0) // while next port is less than endport and also while there are still connecting fds
  {
    while (inflight < MAX_INFLIGHT && nextport <= endport) // launch new non-blocking connects until cap
    {
      int sockfd = start_connect(targetip, nextport);
      if (sockfd == -1)
      {
        nextport++;
        continue;
      }
      
      // Register socket with epoll
      struct epoll_event ev;
      ev.events = EPOLLOUT; // config for letting us know when the socket is writeable, indicative of success or failure
      ev.data.fd = sockfd; // label of fd to be returned when the fd is ready
      epoll_ctl(epfd, EPOLL_CTL_ADD, sockfd, &ev); // tell kernel to watch sockfd and let me know when its writeable
      
      fdtoport[sockfd] = nextport; // 
      nextport++;
      inflight++;
    }
    
    int n = epoll_wait(epfd, events, MAX_EVENTS, -1); // pauses thread until one of FDs registered becomes ready
    if (n == -1)
    {
      perror("epoll_wait");
      break;
    }

    for (int i = 0; i < n; i++) // loop through what became ready
    {
      // recover which fd and lookup the port this event is about
      int sockfd = events[i].data.fd;
      int port = fdtoport[sockfd];

      // finding out whether the connection succeeded, lets ask the kernel
      int so_error;
      socklen_t len = sizeof(so_error);
      getsockopt(sockfd, SOL_SOCKET, SO_ERROR, &so_error, &len); // 0 returned for success

      if (so_error == 0)
      {
        printf("Port %d: OPEN\n", port);
      }

      // cleanup
      epoll_ctl(epfd, EPOLL_CTL_DEL, sockfd, NULL); // delete the sockfd from interest list (being watched by kernel)
      close(sockfd);
      inflight--;

    }
  }
  close(epfd);
  printf("Scan complete. \n");
  return 0;
  

}
