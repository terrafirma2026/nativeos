// The desktop and the authenticated file/command owner have independent
// stacks. The SSH executor stays on its original stack and resumes peers.
static struct {
    void (*call)(void *);
    void *arg;
    unsigned ready;
} remote_call;
static void run_remote(void){
    remote_call.call(remote_call.arg);
    remote_call.call=NULL;
    remote_call.arg=NULL;
    remote_call.ready=1;
}
void lab_async(void (*call)(void *),void *arg){
    if(remote_job.run||remote_call.ready)stop("Overlapping command owners");
    remote_call.call=call;
    remote_call.arg=arg;
    // Stack space is acquired only once, on first use. On a machine
    // without sufficient RAM, retain the ordinary foreground bridge.
    if(!task_start_pages(&remote_job,&remote_job,run_remote,32))run_remote();
}
int lab_async_done(void){
    if(!remote_call.ready)return 0;
    remote_call.ready=0;
    return 1;
}
