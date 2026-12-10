#include "internal.h"
#ifndef _WIN32
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <unistd.h>
#include <sys/wait.h>
#include <pthread.h>
#include <time.h>
extern char **environ;

struct Y1Child { Y1Resource resource; pid_t pid; };

static pid_t wait_child(pid_t pid,int *status,int options) {
    pid_t result;
    do { result=waitpid(pid,status,options); } while(result<0&&errno==EINTR);
    return result;
}

static bool close_child(Y1Resource *resource) {
    return wait_child(((Y1Child *)resource)->pid,NULL,0)>0;
}

Y1Status y1_process_start(Y1Context *ctx,Y1Strings args,Y1String output,Y1String error,Y1Child **out) {
    if(!args.size||!args.data[0].size)
        return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"process requires a nonempty executable argv");
    if(args.size>SIZE_MAX/sizeof(char *)-1)
        return y1_rt_error(ctx,Y1_ERROR_MEMORY,"process argument array overflow");
    char **argv=y1_alloc(ctx,(args.size+1)*sizeof(*argv));
    if(!argv) return Y1_ERROR_MEMORY;
    char *output_path=NULL,*error_path=NULL;
    Y1Status status=y1_rt_os_text(ctx,output,&output_path);
    if(!status) status=y1_rt_os_text(ctx,error,&error_path);
    size_t used=0;
    while(!status&&used<args.size) {
        status=y1_rt_os_text(ctx,args.data[used],&argv[used]);
        if(!status) ++used;
    }
    argv[used]=NULL;
    Y1Child *child=NULL;
    if(!status) {
        child=y1_alloc(ctx,sizeof(*child));
        if(!child) status=Y1_ERROR_MEMORY;
    }
    if(!status) {
        posix_spawn_file_actions_t actions;
        int failure=posix_spawn_file_actions_init(&actions);
        if(!failure) {
            failure=posix_spawn_file_actions_addopen(&actions,0,"/dev/null",O_RDONLY,0);
            if(!failure) failure=posix_spawn_file_actions_addopen(&actions,1,output_path,O_WRONLY|O_CREAT|O_TRUNC,0666);
            if(!failure) failure=posix_spawn_file_actions_addopen(&actions,2,error_path,O_WRONLY|O_CREAT|O_TRUNC,0666);
            if(!failure) failure=posix_spawnp(&child->pid,argv[0],&actions,NULL,argv,environ);
            posix_spawn_file_actions_destroy(&actions);
        }
        if(failure) status=y1_rt_error(ctx,Y1_ERROR_IO,"process startup or output redirection failed");
    }
    for(size_t i=0;i<used;++i) y1_free(ctx,argv[i]);
    y1_free(ctx,argv);
    y1_free(ctx,output_path);
    y1_free(ctx,error_path);
    if(status) { y1_free(ctx,child); return status; }
    y1_rt_resource_init(ctx,&child->resource,Y1_RESOURCE_CHILD,close_child);
    *out=child;
    return Y1_OK;
}

Y1Status y1_process_wait_any(Y1Context *ctx,Y1Child *const *children,size_t count,int32_t *index,int32_t *code) {
    if(!count||count>Y1_CHILD_WAIT_LIMIT)
        return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"process wait requires 1 to 64 handles");
    for(size_t i=0;i<count;++i) {
        Y1Status status=y1_rt_resource_check(ctx,(Y1Resource *)children[i],Y1_RESOURCE_CHILD,false);
        if(status) return status;
        for(size_t j=0;j<i;++j) if(children[i]==children[j])
            return y1_rt_error(ctx,Y1_ERROR_ARGUMENT,"duplicate process handle");
    }
    /* Check only supplied children so unrelated child statuses remain waitable. */
    for(;;) {
        for(size_t i=0;i<count;++i) {
            int exit_status;
            pid_t result=wait_child(children[i]->pid,&exit_status,count==1?0:WNOHANG);
            if(result<0) return y1_rt_error(ctx,Y1_ERROR_IO,"process wait failed");
            if(result>0) {
                children[i]->resource.closed=true;
                *index=(int32_t)i;
                *code=WIFEXITED(exit_status)?WEXITSTATUS(exit_status):128+WTERMSIG(exit_status);
                return Y1_OK;
            }
        }
        struct timespec interval={0,2000000};
        while(nanosleep(&interval,&interval)<0&&errno==EINTR) {}
    }
}
static ssize_t write_pipe(int fd,const void *data,size_t size) {
    sigset_t set,previous,pending; sigemptyset(&set); sigaddset(&set,SIGPIPE);
    int error=pthread_sigmask(SIG_BLOCK,&set,&previous); if(error) {errno=error; return -1;}
    sigpending(&pending); bool existed=sigismember(&pending,SIGPIPE)==1;
    ssize_t result=write(fd,data,size); int saved=errno;
    if(result<0&&saved==EPIPE&&!existed) {struct timespec zero={0}; while(sigtimedwait(&set,NULL,&zero)<0&&errno==EINTR) {}}
    pthread_sigmask(SIG_SETMASK,&previous,NULL); errno=saved; return result;
}
typedef struct {
    char *data;
    size_t size, capacity;
} Capture;
static bool append(Capture *c, const char *data, size_t n) {
    if (n > SIZE_MAX - c->size)
        return false;
    if (c->size + n > c->capacity) {
        size_t capacity = c->capacity ? c->capacity : 16384;
        while (capacity < c->size + n) {
            if (capacity > SIZE_MAX / 2)
                return false;
            capacity *= 2;
        }
        char *next = realloc(c->data, capacity);
        if (!next)
            return false;
        c->data = next;
        c->capacity = capacity;
    }
    memcpy(c->data + c->size, data, n);
    c->size += n;
    return true;
}
Y1Status y1_process_run_bytes(Y1Context *y,Y1Strings args,Y1Bytes bytes,Y1String cwd,Y1ProcessResult *out) {
    if(!args.size||!args.data[0].size) return y1_rt_error(y,Y1_ERROR_ARGUMENT,"process requires a nonempty executable argv");
    Y1String input={(const char *)bytes.data,bytes.size};
    if(args.size>SIZE_MAX/sizeof(char *)-1) return y1_rt_error(y,Y1_ERROR_MEMORY,"allocation overflow");
    char **argv=y1_alloc(y,(args.size+1)*sizeof(*argv)); if(!argv) return Y1_ERROR_MEMORY;
    for(size_t i=0;i<args.size;++i) {Y1Status result=y1_rt_os_text(y,args.data[i],argv+i); if(result) return result;}
    char *directory=NULL;
    if(cwd.size) {Y1Status result=y1_rt_os_text(y,cwd,&directory); if(result) return result;}
    int pipes[4][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
    bool failed = false;
    for (int i = 0; i < 4; ++i) {
        if (pipe(pipes[i])) {
            failed = true;
            break;
        }
        for (int j = 0; j < 2; ++j)
            if (fcntl(pipes[i][j], F_SETFD, FD_CLOEXEC) < 0)
                failed = true;
        if (failed)
            break;
    }
    if (failed) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 2; ++j)
                if (pipes[i][j] >= 0)
                    close(pipes[i][j]);
        return y1_rt_error(y,Y1_ERROR_IO,"cannot create process pipes");
    }
    pid_t child = fork();
    if (child < 0) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 2; ++j)
                close(pipes[i][j]);
        return y1_rt_error(y,Y1_ERROR_IO,"process startup failed");
    }
    if (!child) {
        close(pipes[3][0]);
        int failure = 0;
        if (dup2(pipes[0][0], 0) < 0 || dup2(pipes[1][1], 1) < 0 || dup2(pipes[2][1], 2) < 0)
            failure = errno;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 2; ++j)
                if (pipes[i][j] > 2)
                    close(pipes[i][j]);
        if (!failure && directory && *directory && chdir(directory))
            failure = errno;
        if (!failure) {
            signal(SIGPIPE, SIG_DFL);
            execvp(argv[0], argv);
            failure = errno;
        }
        ssize_t ignored;
        do {
            ignored = write(pipes[3][1], &failure, sizeof(failure));
        } while (ignored < 0 && errno == EINTR);
        _exit(127);
    }
    close(pipes[0][0]);
    close(pipes[1][1]);
    close(pipes[2][1]);
    close(pipes[3][1]);
    int startup = 0;
    ssize_t n;
    do {
        n = read(pipes[3][0], &startup, sizeof(startup));
    } while (n < 0 && errno == EINTR);
    close(pipes[3][0]);
    if (n != 0) {
        close(pipes[0][1]);
        close(pipes[1][0]);
        close(pipes[2][0]);
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {
        }
        return y1_rt_error(y,Y1_ERROR_IO,"process startup failed");
    }
    struct pollfd fds[3] = {
        {pipes[0][1], POLLOUT, 0}, {pipes[1][0], POLLIN, 0}, {pipes[2][0], POLLIN, 0}};
    for (int i = 0; i < 3; ++i) {
        int flags = fcntl(fds[i].fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fds[i].fd, F_SETFL, flags | O_NONBLOCK) < 0)
            failed = true;
    }
    size_t written = 0;
    Capture output[2] = {{0}, {0}};
    if (!input.size) {
        close(fds[0].fd);
        fds[0].fd = -1;
    }
    while (!failed && (fds[0].fd >= 0 || fds[1].fd >= 0 || fds[2].fd >= 0)) {
        int ready = poll(fds, 3, -1);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            failed = true;
            break;
        }
        if (fds[0].fd >= 0 && fds[0].revents) {
            size_t amount = input.size - written;
            if (amount > 65536)
                amount = 65536;
            ssize_t count = write_pipe(fds[0].fd, input.data + written, amount);
            if (count > 0)
                written += (size_t)count;
            if (written == input.size || (count < 0 && errno == EPIPE)) {
                close(fds[0].fd);
                fds[0].fd = -1;
            } else if (count < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                failed = true;
        }
        for (int i = 1; i < 3; ++i)
            if (fds[i].fd >= 0 && fds[i].revents) {
                char bytes[8192];
                ssize_t count = read(fds[i].fd, bytes, sizeof(bytes));
                if (count > 0) {
                    if (!append(output + i - 1, bytes, (size_t)count))
                        failed = true;
                } else if (!count) {
                    close(fds[i].fd);
                    fds[i].fd = -1;
                } else if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                    failed = true;
            }
    }
    for (int i = 0; i < 3; ++i)
        if (fds[i].fd >= 0)
            close(fds[i].fd);
    if (failed)
        kill(child, SIGKILL);
    int status = 0;
    pid_t reaped;
    do {
        reaped = waitpid(child, &status, 0);
    } while (reaped < 0 && errno == EINTR);
    char *standard = y1_rt_string(y, output[0].data ? output[0].data : "", output[0].size),
         *errors = y1_rt_string(y, output[1].data ? output[1].data : "", output[1].size);
    free(output[0].data);
    free(output[1].data);
    if (!standard || !errors) return Y1_ERROR_MEMORY;
    if (failed || reaped < 0)
        return y1_rt_error(y,Y1_ERROR_IO,"process pipe failure");
    *out=(Y1ProcessResult){WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status),{(const unsigned char *)standard,output[0].size},{(const unsigned char *)errors,output[1].size}};
    return Y1_OK;
}
#endif
