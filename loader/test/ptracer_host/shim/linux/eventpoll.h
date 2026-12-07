// Host shim: bionic's <linux/eventpoll.h> coexists with <fcntl.h>; glibc's uapi copy does not.
#pragma once
#include <sys/epoll.h>
