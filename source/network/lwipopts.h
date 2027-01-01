#pragma once
// IP-only interface. Native's drivers own Ethernet, ARP, DHCP and ICMP.
#define NO_SYS 1
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
#define LWIP_NETIF_API 0
#define LWIP_ARP 0
#define LWIP_ETHERNET 0
#define LWIP_ICMP 0
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define LWIP_DNS 1
#define DNS_TABLE_SIZE 2
#define DNS_MAX_SERVERS 1
#define DNS_MAX_REQUESTS 2
#define LWIP_STATS 0
#define LWIP_NOASSERT 1
#define LWIP_PROVIDE_ERRNO 1
#define LWIP_TCP_KEEPALIVE 0
#define LWIP_TCP_TIMESTAMPS 0
#define TCP_MSS 1460
#define TCP_WND 16384
#define TCP_SND_BUF 16384
#define TCP_QUEUE_OOSEQ 1
#define TCP_OOSEQ_MAX_PBUFS 4
#define TCP_LISTEN_BACKLOG 1
#define MEMP_NUM_SYS_TIMEOUT (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 24)
#define MEMP_NUM_TCP_PCB 30
#define MEMP_NUM_TCP_PCB_LISTEN 3
#define MEMP_NUM_TCP_SEG 96
#define MEMP_NUM_UDP_PCB 7
#define PBUF_POOL_SIZE 44
#define MEM_SIZE (112*1024)
#define MEM_ALIGNMENT 8
#define LWIP_HOOK_TCP_ISN(lip,lp,rip,rp) net_random()
#define SYS_LIGHTWEIGHT_PROT 0
