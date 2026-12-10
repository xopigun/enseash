/*
 * enseash - ENSEA micro shell
 *
 * Question 5: measure the execution time of each command with
 * clock_gettime() and show it in the prompt next to the exit code.
 * (Question 2: read-eval-print loop. Question 3: "exit" and <ctrl>+d.
 *  Question 4: exit code or signal in the prompt.)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WELCOME_MESSAGE "Bienvenue dans le Shell ENSEA.\nPour quitter, tapez 'exit'.\n"
#define PROMPT "enseash % "
/*
 * Prompts showing how the previous command ended (exit code or signal) and
 * how long it ran, in milliseconds.
 * These are snprintf() formats: "%%" prints a single '%'.
 */
#define PROMPT_EXIT_FORMAT "enseash [exit:%d|%ldms] %% "
#define PROMPT_SIGNAL_FORMAT "enseash [sign:%d|%ldms] %% "
#define EXIT_COMMAND "exit"
#define EXIT_MESSAGE "Bye bye...\n"
#define NEWLINE "\n"

/* Upper bound used with strnlen(), larger than any message the shell prints. */
#define MAX_MESSAGE_SIZE 1024

/* Longest command line we accept, terminating '\0' included. */
#define MAX_COMMAND_SIZE 256

/* Room for the longest prompt, terminating '\0' included. */
#define MAX_PROMPT_SIZE 64

/* Value of "status" before any command has been run: plain prompt. */
#define NO_STATUS -1

/* Unit conversions for the elapsed time. */
#define MS_PER_SECOND 1000L
#define NS_PER_MS 1000000L

/*
 * Write a whole null-terminated string to a file descriptor.
 * write() may send fewer bytes than requested, so we loop until everything
 * has been written. The shell is useless without its output, so a write
 * error is fatal.
 */
static void write_message(int fd, const char *message)
{
    size_t remaining = strnlen(message, MAX_MESSAGE_SIZE);

    while (remaining > 0) {
        ssize_t written = write(fd, message, remaining);

        if (written == -1) {
            perror("write");
            exit(EXIT_FAILURE);
        }
        message += written;
        remaining -= (size_t) written;
    }
}

static void display_welcome_message(void)
{
    write_message(STDOUT_FILENO, WELCOME_MESSAGE);
}

/*
 * Display the prompt. status is the value filled by waitpid() for the
 * previous command, or NO_STATUS if no command has been run yet, and
 * elapsed_ms is how long that command ran.
 * WIFEXITED/WEXITSTATUS give the exit code of a command that ended normally,
 * WIFSIGNALED/WTERMSIG the signal that killed it.
 */
static void display_prompt(int status, long elapsed_ms)
{
    char prompt[MAX_PROMPT_SIZE];

    if (status == NO_STATUS) {
        write_message(STDOUT_FILENO, PROMPT);
        return;
    }

    if (WIFEXITED(status)) {
        snprintf(prompt, sizeof(prompt), PROMPT_EXIT_FORMAT,
                 WEXITSTATUS(status), elapsed_ms);
    } else if (WIFSIGNALED(status)) {
        snprintf(prompt, sizeof(prompt), PROMPT_SIGNAL_FORMAT,
                 WTERMSIG(status), elapsed_ms);
    } else {
        strncpy(prompt, PROMPT, sizeof(prompt));
    }
    write_message(STDOUT_FILENO, prompt);
}

static void display_exit_message(void)
{
    write_message(STDOUT_FILENO, EXIT_MESSAGE);
}

/*
 * Read one command line from standard input into command (size bytes).
 * The trailing newline is removed so the string can be passed to exec.
 * Returns the length of the command, or -1 at end of input (<ctrl>+d).
 */
static ssize_t read_command(char *command, size_t size)
{
    ssize_t length = read(STDIN_FILENO, command, size - 1);

    if (length == -1) {
        perror("read");
        exit(EXIT_FAILURE);
    }
    if (length == 0) {
        return -1;
    }

    command[length] = '\0';
    if (command[length - 1] == '\n') {
        length--;
        command[length] = '\0';
    }
    return length;
}

/*
 * True if the command is exactly "exit". Comparing sizeof(EXIT_COMMAND)
 * bytes includes the terminating '\0', so "exitfoo" is not taken for "exit".
 */
static int is_exit_command(const char *command)
{
    return strncmp(command, EXIT_COMMAND, sizeof(EXIT_COMMAND)) == 0;
}

/*
 * Read the monotonic clock. CLOCK_MONOTONIC never jumps backwards (unlike
 * the wall clock, which can be changed by the user or by NTP), so the
 * difference of two readings is a reliable duration.
 */
static void get_time(struct timespec *time)
{
    if (clock_gettime(CLOCK_MONOTONIC, time) == -1) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
}

/* Duration between two clock readings, in milliseconds. */
static long elapsed_milliseconds(const struct timespec *start,
                                 const struct timespec *end)
{
    return (end->tv_sec - start->tv_sec) * MS_PER_SECOND
         + (end->tv_nsec - start->tv_nsec) / NS_PER_MS;
}

/*
 * Run a command without arguments in a child process and wait for it.
 * execlp() searches the PATH, so "fortune" or "date" work as in a real shell.
 * The child only returns from execlp() on failure: it then reports the error
 * and exits, so the shell itself keeps running.
 * The clock is read just before fork() and just after waitpid(), so
 * *elapsed_ms is the time the command took, process creation included.
 * Returns the status filled by waitpid(), or NO_STATUS if the command could
 * not be started or waited for.
 */
static int execute_command(const char *command, long *elapsed_ms)
{
    int status;
    struct timespec start;
    struct timespec end;
    pid_t pid;

    get_time(&start);
    pid = fork();

    if (pid == -1) {
        perror("fork");
        return NO_STATUS;
    }

    if (pid == 0) {
        execlp(command, command, (char *) NULL);
        perror(command);
        exit(EXIT_FAILURE);
    }

    if (waitpid(pid, &status, 0) == -1) {
        perror("waitpid");
        return NO_STATUS;
    }
    get_time(&end);

    *elapsed_ms = elapsed_milliseconds(&start, &end);
    return status;
}

int main(void)
{
    char command[MAX_COMMAND_SIZE];
    int status = NO_STATUS;
    long elapsed_ms = 0;

    display_welcome_message();

    while (1) {
        ssize_t length;

        display_prompt(status, elapsed_ms);
        length = read_command(command, sizeof(command));
        if (length == -1) {
            /* <ctrl>+d leaves the cursor after the prompt: start a new line. */
            write_message(STDOUT_FILENO, NEWLINE);
            break;
        }
        if (is_exit_command(command)) {
            break;
        }
        /*
         * An empty line just gives the prompt back, like bash, and keeps the
         * status of the last command that was actually run.
         */
        if (length > 0) {
            status = execute_command(command, &elapsed_ms);
        }
    }

    display_exit_message();
    return EXIT_SUCCESS;
}
