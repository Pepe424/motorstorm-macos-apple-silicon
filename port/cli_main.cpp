// The command-line and macOS app entry points share the same game runtime.
#ifdef MOTORSTORM_PGO_GEN
#include <signal.h>
#include <unistd.h>
extern "C" int __llvm_profile_write_file(void);
static void pgo_sigterm_handler(int)
{
    __llvm_profile_write_file();
    _exit(0);
}
#endif

extern "C" int motorstorm_main(int argc, char** argv);

int main(int argc, char** argv)
{
#ifdef MOTORSTORM_PGO_GEN
    signal(SIGTERM, pgo_sigterm_handler);
#endif
    return motorstorm_main(argc, argv);
}
