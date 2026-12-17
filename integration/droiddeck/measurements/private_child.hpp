#pragma once
struct Child {
    pid_t pid=-1;
    int start(const std::string& dir,const std::string& bin,bool sr) {
        int fds[2];
        check(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fds),"socketpair");
        const std::string path=dir+"/"+bin;
        const std::string ld=dir+":/vendor/lib64:/system/lib64";
        const std::string dsp=dir+(sr?"":"/1080")+";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp";
        std::string fd=std::to_string(fds[1]);
        pid=fork();
        if(!pid) {
            close(fds[0]);
            if(fcntl(fds[1],F_SETFD,0)<0) _exit(125);
            setenv("LD_LIBRARY_PATH",ld.c_str(),1);
            setenv("ADSP_LIBRARY_PATH",dsp.c_str(),1);
            alarm(50);
            if(sr) execl(path.c_str(),bin.c_str(),"--client-fd",fd.c_str(),"--dir",dir.c_str(),nullptr);
            else execl(path.c_str(),bin.c_str(),fd.c_str(),nullptr);
            _exit(127);
        }
        close(fds[1]);
        if(pid<0) { close(fds[0]); throw std::runtime_error("fork"); }
        return fds[0];
    }
    bool finish() {
        if(pid<=0)return true;
        int status=0;
        for(int i=0;i<500;i++) {
            auto rc=waitpid(pid,&status,WNOHANG);
            if(rc==pid){pid=-1;return WIFEXITED(status)&&WEXITSTATUS(status)==0;}
            if(rc<0 && errno!=EINTR){pid=-1;return false;}
            usleep(10000);
        }
        kill(pid,SIGKILL);
        while(waitpid(pid,&status,0)<0 && errno==EINTR){}
        pid=-1;return false;
    }
    ~Child(){ finish(); }
};
