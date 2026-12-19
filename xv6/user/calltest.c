#include "kernel/types.h"
#include "user/user.h"

int
main(void)
{
  int pid = getpid();
  int before = getsyscalls(pid);
  getpid();
  uptime();
  int after = getsyscalls(pid);

  // Both calls above and the second query itself contribute to the difference.
  if (before < 0 || after - before != 3 || getsyscalls(0) != -1 ||
      getsyscalls(__INT_MAX__) != -1) {
    fprintf(2, "calltest failed: before=%d after=%d\n", before, after);
    exit(1);
  }

  printf("calltest passed: before=%d after=%d\n", before, after);
  exit(0);
}
