// Diagnostic launch only. The child inherits exactly one endpoint of
// the unnamed socket pair. This does not change UIDs or grant permissions.
#pragma once
#include "wire.hpp"
#include <spawn.h>
#include <sys/wait.h>
#include <cstdio>

namespace zr::link {
class Child {
    pid_t pid=-1;
public:
    Child()=default;
    Child(const Child&)=delete;
    ~Child(){reap();}
    bool reap(){
        if(pid<=0)return false;
        int status{};
        pid_t rc;
        do rc=waitpid(pid,&status,0);while(rc<0 && errno==EINTR);
        auto expected=pid;
        pid=-1;
        return rc==expected && WIFEXITED(status) && !WEXITSTATUS(status);
    }
    int start(const char* path){
        if(pid!=-1 || !path || !*path)throw std::runtime_error("owner path");
        int pair[2];
        if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair))
            throw std::runtime_error("socketpair");
        Channel host(pair[0]),peer(pair[1]);
        if(host.fd<3 || peer.fd<3)throw std::runtime_error("diagnostic requires standard descriptors");
        // In the child replace the host endpoint with a non-CLOEXEC
        // duplicate of the other side. The original closes at exec.
        char num[32];
        snprintf(num,sizeof(num),"%d",host.fd);
        char* args[]={const_cast<char*>(path),num,nullptr};
        posix_spawn_file_actions_t actions;
        if(posix_spawn_file_actions_init(&actions))throw std::runtime_error("spawn actions");
        int rc=posix_spawn_file_actions_adddup2(&actions,peer.fd,host.fd);
        pid_t child=-1;
        if(!rc)rc=posix_spawn(&child,path,&actions,nullptr,args,environ);
        posix_spawn_file_actions_destroy(&actions);
        if(rc || child<=0)throw std::runtime_error("spawn owner");
        pid=child;
        int fd=host.fd;
        host.fd=-1;
        fprintf(stderr,"link started client=%d owner=%d\n",int(getpid()),int(pid));
        return fd;
    }
};
} // namespace zr::link
