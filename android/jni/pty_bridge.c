#define _GNU_SOURCE
// pty_bridge.c — Native JNI PTY launcher for running the bundled TicTacToe TUI
// binary inside a real pseudo-terminal on Android.
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int open_pty_pair(int* master_out, int* slave_out, int cols, int rows) {
  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0) return -1;
  if (grantpt(master) != 0 || unlockpt(master) != 0) {
    close(master);
    return -1;
  }
  char* slave_name = ptsname(master);
  if (!slave_name) {
    close(master);
    return -1;
  }
  int slave = open(slave_name, O_RDWR | O_NOCTTY);
  if (slave < 0) {
    close(master);
    return -1;
  }
  struct winsize ws;
  memset(&ws, 0, sizeof(ws));
  ws.ws_col = (unsigned short)(cols > 0 ? cols : 64);
  ws.ws_row = (unsigned short)(rows > 0 ? rows : 24);
  ioctl(master, TIOCSWINSZ, &ws);
  *master_out = master;
  *slave_out = slave;
  return 0;
}

JNIEXPORT jintArray JNICALL
Java_com_dx4white_tictactoe_PtyBridge_spawn(JNIEnv* env, jclass cls,
                                            jstring jBinPath, jstring jHomeDir,
                                            jint cols, jint rows) {
  (void)cls;
  const char* bin_path = (*env)->GetStringUTFChars(env, jBinPath, NULL);
  const char* home_dir = (*env)->GetStringUTFChars(env, jHomeDir, NULL);
  if (!bin_path || !home_dir) {
    if (bin_path) (*env)->ReleaseStringUTFChars(env, jBinPath, bin_path);
    if (home_dir) (*env)->ReleaseStringUTFChars(env, jHomeDir, home_dir);
    return NULL;
  }

  int master = -1, slave = -1;
  if (open_pty_pair(&master, &slave, cols, rows) != 0) {
    (*env)->ReleaseStringUTFChars(env, jBinPath, bin_path);
    (*env)->ReleaseStringUTFChars(env, jHomeDir, home_dir);
    return NULL;
  }

  pid_t pid = fork();
  if (pid < 0) {
    close(master);
    close(slave);
    (*env)->ReleaseStringUTFChars(env, jBinPath, bin_path);
    (*env)->ReleaseStringUTFChars(env, jHomeDir, home_dir);
    return NULL;
  }

  if (pid == 0) {
    // Child process
    close(master);
    setsid();
    ioctl(slave, TIOCSCTTY, 0);
    dup2(slave, STDIN_FILENO);
    dup2(slave, STDOUT_FILENO);
    dup2(slave, STDERR_FILENO);
    if (slave > 2) close(slave);

    setenv("HOME", home_dir, 1);
    setenv("USER", "Android", 1);
    setenv("TERM", "xterm-256color", 1);
    setenv("COLORTERM", "truecolor", 1);
    chdir(home_dir);

    char* const argv[] = {(char*)bin_path, NULL};
    execv(bin_path, argv);
    _exit(127);
  }

  // Parent process
  close(slave);
  (*env)->ReleaseStringUTFChars(env, jBinPath, bin_path);
  (*env)->ReleaseStringUTFChars(env, jHomeDir, home_dir);

  jintArray res = (*env)->NewIntArray(env, 2);
  if (res) {
    jint vals[2] = {(jint)master, (jint)pid};
    (*env)->SetIntArrayRegion(env, res, 0, 2, vals);
  }
  return res;
}

JNIEXPORT jint JNICALL
Java_com_dx4white_tictactoe_PtyBridge_read(JNIEnv* env, jclass cls,
                                           jint fd, jbyteArray jBuf) {
  (void)cls;
  if (fd < 0 || !jBuf) return -1;
  jsize cap = (*env)->GetArrayLength(env, jBuf);
  if (cap <= 0) return 0;
  jbyte* buf = (*env)->GetByteArrayElements(env, jBuf, NULL);
  if (!buf) return -1;
  ssize_t n;
  do {
    n = read(fd, buf, (size_t)cap);
  } while (n < 0 && errno == EINTR);
  (*env)->ReleaseByteArrayElements(env, jBuf, buf, 0);
  return (jint)n;
}

JNIEXPORT jint JNICALL
Java_com_dx4white_tictactoe_PtyBridge_write(JNIEnv* env, jclass cls,
                                            jint fd, jbyteArray jData, jint len) {
  (void)cls;
  if (fd < 0 || !jData || len <= 0) return -1;
  jbyte* data = (*env)->GetByteArrayElements(env, jData, NULL);
  if (!data) return -1;
  size_t off = 0;
  while (off < (size_t)len) {
    ssize_t n = write(fd, data + off, (size_t)len - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      (*env)->ReleaseByteArrayElements(env, jData, data, JNI_ABORT);
      return -1;
    }
    off += (size_t)n;
  }
  (*env)->ReleaseByteArrayElements(env, jData, data, JNI_ABORT);
  return (jint)off;
}

JNIEXPORT void JNICALL
Java_com_dx4white_tictactoe_PtyBridge_resize(JNIEnv* env, jclass cls,
                                             jint fd, jint pid, jint cols, jint rows) {
  (void)env;
  (void)cls;
  if (fd < 0 || cols <= 0 || rows <= 0) return;
  struct winsize ws;
  memset(&ws, 0, sizeof(ws));
  ws.ws_col = (unsigned short)cols;
  ws.ws_row = (unsigned short)rows;
  ioctl(fd, TIOCSWINSZ, &ws);
  if (pid > 0) kill((pid_t)pid, SIGWINCH);
}

JNIEXPORT void JNICALL
Java_com_dx4white_tictactoe_PtyBridge_close(JNIEnv* env, jclass cls,
                                            jint fd, jint pid) {
  (void)env;
  (void)cls;
  if (fd >= 0) close(fd);
  if (pid > 0) {
    kill((pid_t)pid, SIGHUP);
    kill((pid_t)pid, SIGTERM);
    int status = 0;
    waitpid((pid_t)pid, &status, WNOHANG);
  }
}
