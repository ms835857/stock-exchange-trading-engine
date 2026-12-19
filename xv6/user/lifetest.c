#include "kernel/types.h"
#include "user/user.h"

static void
fail(const char *reason)
{
  fprintf(2, "lifetest: FAIL: %s\n", reason);
  exit(1);
}

int
main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "--after-exec") == 0) {
    uint64 age = getlifetime();
    printf("lifetest: child after exec = %lu ticks\n", age);
    if (age < 3)
      fail("exec reset the child's lifetime");
    exit(0);
  }

  uint64 before = getlifetime();
  if (pause(5) < 0)
    fail("pause failed");
  uint64 after = getlifetime();
  printf("lifetest: before = %lu ticks, after = %lu ticks\n", before, after);
  if (after < before || after - before < 5)
    fail("lifetime did not advance by at least five ticks");

  uint fork_started = uptime();
  int pid = fork();
  if (pid < 0)
    fail("fork failed");
  if (pid == 0) {
    uint64 child_age = getlifetime();
    uint since_fork = (uint)uptime() - fork_started;
    printf("lifetest: fresh child = %lu ticks\n", child_age);
    if (child_age > since_fork)
      fail("child inherited the parent's lifetime");
    if (pause(3) < 0)
      fail("child pause failed");
    char *child_argv[] = {"lifetest", "--after-exec", 0};
    exec("/lifetest", child_argv);
    fail("exec failed");
  }

  int status;
  if (wait(&status) != pid || status != 0)
    fail("child test failed");
  printf("lifetest: PASS\n");
  exit(0);
}
