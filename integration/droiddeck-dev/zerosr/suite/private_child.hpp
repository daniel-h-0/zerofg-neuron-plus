#ifndef ZERO_PRIVATE_CHILD_HPP
#define ZERO_PRIVATE_CHILD_HPP
struct Child {
    pid_t pid=-1;
    Child()=default;
    Child(const Child&)=delete;
    Child& operator=(const Child&)=delete;
#ifdef ZERO_CHECK
    int start_private(int height) {
        check(pid<=0,"worker already running");
        int fd=zero_spawn(height,&pid);
        check(fd>=0,"worker launch");
        return fd;
    }
#endif
    int start(const std::string& dir,const std::string& bin,bool sr,int height=1080,
              unsigned paced_slots=0) {
        check(pid<=0,"worker already running");
        check(height==720 || height==1080,"worker height");
        check(paced_slots<=18000,"worker duration");
#ifdef ZERO_CHECK
        (void)dir; (void)bin;
        return start_private(sr ? 0 : height);
#else
        int fds[2];
        const std::string path=dir+"/"+bin;
        // Match zero_spawn's process-local framework and FastRPC order.
        const std::string ld="LD_LIBRARY_PATH="+dir+":/system/lib64:/vendor/lib64";
        const std::string dsp="ADSP_LIBRARY_PATH="+dir+(sr?"":"/"+std::to_string(height))+
            ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/system/lib/rfsa/adsp";
        // Do all allocation and environment work before fork. setenv in a
        // child of a threaded process can deadlock on an inherited lock.
        std::vector<const char*> env{ld.c_str(),dsp.c_str()};
        for(char **entry=environ;entry && *entry;++entry) {
            if(strncmp(*entry,"LD_LIBRARY_PATH=",16) && strncmp(*entry,"ADSP_LIBRARY_PATH=",18))
                env.push_back(*entry);
        }
        env.push_back(nullptr);
        char fd[24];
        const char* sr_args[]={bin.c_str(),"--client-fd",fd,"--dir",dir.c_str(),nullptr};
        const char* fg_args[]={bin.c_str(),fd,nullptr};
        const char* program=path.c_str();
        auto argv=const_cast<char* const*>(sr?sr_args:fg_args);
        auto envp=const_cast<char* const*>(env.data());
        check(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fds),"socketpair");
        if(fds[1]<3 || fds[1]>65535) {
            close(fds[0]);close(fds[1]);throw std::runtime_error("worker descriptor range");
        }
        snprintf(fd,sizeof(fd),"%d",fds[1]);
        pid=fork();
        if(!pid) {
            close(fds[0]);
            if(fcntl(fds[1],F_SETFD,0)<0) _exit(125);
            // The timer survives exec. Leave room for the measured
            // 120 Hz run as well as loading, warmup and shutdown.
            alarm(50+(paced_slots+119)/120);
            execve(program,argv,envp);
            _exit(127);
        }
        close(fds[1]);
        if(pid<0) { close(fds[0]); throw std::runtime_error("fork"); }
        return fds[0];
#endif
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
#endif
