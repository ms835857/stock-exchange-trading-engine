#include "kernel/types.h"
#include "user/user.h"

int
main(void)
{
  int gate[2];
  int priorities[3] = {1, 5, 9};
  int i, status;
  char token = 'x';

  if (setpriority(-1, 5) != -1 ||
      setpriority(getpid(), 0) != -1 ||
      setpriority(getpid(), 10) != -1 ||
      setpriority(999999, 5) != -1) {
    printf("priotest: invalid request accepted\n");
    exit(1);
  }
  if (pipe(gate) < 0) {
    printf("priotest: pipe failed\n");
    exit(1);
  }

  for (i = 0; i < 3; i++) {
    int pid = fork();
    if (pid < 0) {
      printf("priotest: fork failed\n");
      exit(1);
    }
    if (pid == 0) {
      close(gate[1]);
      if (read(gate[0], &token, 1) != 1) exit(1);
      volatile int work;
      for (work = 0; work < 2000000; work++) {}
      printf("priotest: priority %d pid %d finished\n", priorities[i], getpid());
      exit(0);
    }
    if (setpriority(pid, priorities[i]) != 0) {
      printf("priotest: setpriority failed for pid %d\n", pid);
      exit(1);
    }
  }

  close(gate[0]);
  for (i = 0; i < 3; i++) {
    if (write(gate[1], &token, 1) != 1) exit(1);
  }
  close(gate[1]);
  for (i = 0; i < 3; i++) {
    if (wait(&status) < 0 || status != 0) {
      printf("priotest: child failed\n");
      exit(1);
    }
  }
  printf("priotest: PASS\n");
  exit(0);
}
