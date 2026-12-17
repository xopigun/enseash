/*
 * enseash - ENSEA micro shell
 *
 * Question 8: connect commands with pipes ("ls | wc -l").
 * (Question 2: read-eval-print loop. Question 3: "exit" and <ctrl>+d.
 *  Question 4: exit code or signal in the prompt.
 *  Question 5: execution time measured with clock_gettime().
 *  Question 6: commands with arguments.
 *  Question 7: redirections with '<' and '>'.)
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
 * Most words accepted on a command line. argv gets one more slot for the
 * NULL pointer that execvp() expects at the end of the list.
 */
#define MAX_ARGUMENTS 32

/*
 * Characters separating the words of a command line. "\r" is included so
 * that a line pasted with Windows line endings ("\r\n") still works.
 */
#define ARGUMENT_SEPARATORS " \t\r"

#define TOO_MANY_ARGUMENTS_MESSAGE "enseash: too many arguments\n"

/* Returned by split_command() when the line has too many words. */
#define TOO_MANY_ARGUMENTS -1

#define INPUT_REDIRECTION "<"
#define OUTPUT_REDIRECTION ">"
#define PIPE_OPERATOR "|"

#define SYNTAX_ERROR_MESSAGE "enseash: syntax error\n"

/* Returned by the parsing functions when a file or a command is missing. */
#define SYNTAX_ERROR -1

/* Output files: created if missing, emptied otherwise, with mode rw-r--r--. */
#define OUTPUT_FLAGS (O_WRONLY | O_CREAT | O_TRUNC)
#define OUTPUT_MODE (S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH)

/* Files replacing stdin and stdout, NULL when there is no redirection. */
struct redirections {
    const char *input_file;
    const char *output_file;
};

/* One command of a pipeline: argv points inside the words of the line. */
struct command {
    char **argv;
    struct redirections files;
};

/*
 * Most commands in a pipeline: they are separated by "|", so at most every
 * other word of the line starts a command.
 */
#define MAX_COMMANDS ((MAX_ARGUMENTS + 1) / 2)

/* Indexes of the two descriptors filled by pipe(). */
#define PIPE_READ 0
#define PIPE_WRITE 1

/* Marks a descriptor that is not used (first or last command of a pipeline). */
#define NO_FD -1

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
 * Split the command line into words, in place: strtok() replaces each
 * separator by '\0' and argv[i] points to the start of word i, inside
 * command. Several spaces in a row count as one separator.
 * argv is terminated by a NULL pointer, as execvp() requires, so it must
 * have room for MAX_ARGUMENTS + 1 pointers.
 * Returns the number of words (0 for an empty or blank line), or
 * TOO_MANY_ARGUMENTS if the line has more than MAX_ARGUMENTS words.
 */
static int split_command(char *command, char *argv[])
{
    int argc = 0;
    char *word = strtok(command, ARGUMENT_SEPARATORS);

    while (word != NULL) {
        if (argc == MAX_ARGUMENTS) {
            return TOO_MANY_ARGUMENTS;
        }
        argv[argc] = word;
        argc++;
        word = strtok(NULL, ARGUMENT_SEPARATORS);
    }
    argv[argc] = NULL;
    return argc;
}

/*
 * True if the command name is exactly "exit". Comparing sizeof(EXIT_COMMAND)
 * bytes includes the terminating '\0', so "exitfoo" is not taken for "exit".
 * Arguments are ignored: "exit 0" also leaves the shell.
 */
static int is_exit_command(const char *name)
{
    return strncmp(name, EXIT_COMMAND, sizeof(EXIT_COMMAND)) == 0;
}

static int is_input_redirection(const char *word)
{
    return strncmp(word, INPUT_REDIRECTION, sizeof(INPUT_REDIRECTION)) == 0;
}

static int is_output_redirection(const char *word)
{
    return strncmp(word, OUTPUT_REDIRECTION, sizeof(OUTPUT_REDIRECTION)) == 0;
}

/*
 * Move the redirections out of argv: "<", ">" and the file names following
 * them are stored in files and removed from argv, because the command must
 * not receive them as arguments.
 * Returns the number of words left in argv, or SYNTAX_ERROR if a file name
 * is missing (nothing, or another operator, after "<" or ">") or if no
 * command is left.
 */
static int extract_redirections(char *argv[], struct redirections *files)
{
    int kept = 0;
    int i = 0;

    files->input_file = NULL;
    files->output_file = NULL;

    while (argv[i] != NULL) {
        int is_input = is_input_redirection(argv[i]);

        if (is_input || is_output_redirection(argv[i])) {
            const char *file = argv[i + 1];

            if (file == NULL || is_input_redirection(file)
                || is_output_redirection(file)) {
                return SYNTAX_ERROR;
            }
            if (is_input) {
                files->input_file = file;
            } else {
                files->output_file = file;
            }
            i += 2;
        } else {
            argv[kept] = argv[i];
            kept++;
            i++;
        }
    }
    argv[kept] = NULL;

    return kept == 0 ? SYNTAX_ERROR : kept;
}

static int is_pipe(const char *word)
{
    return strncmp(word, PIPE_OPERATOR, sizeof(PIPE_OPERATOR)) == 0;
}

/*
 * Split the words of the line into the commands of a pipeline. Each "|" is
 * replaced by NULL, which ends the argument list of the command before it,
 * so every command gets its own argv without any copy.
 * Returns the number of commands (1 when there is no "|"), or SYNTAX_ERROR
 * if a command is missing around a "|" or if a redirection is invalid.
 */
static int split_pipeline(char *words[], struct command commands[])
{
    int count = 0;
    int start = 0;
    int is_last = 0;

    while (!is_last) {
        struct redirections files;
        int end = start;

        while (words[end] != NULL && !is_pipe(words[end])) {
            end++;
        }
        is_last = words[end] == NULL;
        words[end] = NULL;

        if (extract_redirections(&words[start], &files) == SYNTAX_ERROR) {
            return SYNTAX_ERROR;
        }
        commands[count].argv = &words[start];
        commands[count].files = files;
        count++;
        start = end + 1;
    }
    return count;
}

/* Close a descriptor, unless it is NO_FD. */
static void close_fd(int fd)
{
    if (fd != NO_FD && close(fd) == -1) {
        perror("close");
        exit(EXIT_FAILURE);
    }
}

/*
 * Make target_fd (stdin or stdout) refer to the same file or pipe as fd,
 * then close fd, which is no longer needed. Does nothing for NO_FD.
 * Called in a child only: the shell keeps its own stdin and stdout.
 */
static void replace_fd(int fd, int target_fd)
{
    if (fd == NO_FD) {
        return;
    }
    if (dup2(fd, target_fd) == -1) {
        perror("dup2");
        exit(EXIT_FAILURE);
    }
    close_fd(fd);
}

/*
 * Make target_fd (stdin or stdout) refer to file. An error ends the child,
 * so the command is not run with the wrong input or output.
 */
static void redirect(const char *file, int flags, int target_fd)
{
    int fd = open(file, flags, OUTPUT_MODE);

    if (fd == -1) {
        perror(file);
        exit(EXIT_FAILURE);
    }
    replace_fd(fd, target_fd);
}

static void apply_redirections(const struct redirections *files)
{
    if (files->input_file != NULL) {
        redirect(files->input_file, O_RDONLY, STDIN_FILENO);
    }
    if (files->output_file != NULL) {
        redirect(files->output_file, OUTPUT_FLAGS, STDOUT_FILENO);
    }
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
 * Start a command in a child process, without waiting for it.
 * input_fd and output_fd are the pipe ends replacing its stdin and stdout,
 * or NO_FD. unused_fd is the read end of the output pipe: the child inherits
 * it but it belongs to the next command, so the child closes it.
 * The files given with '<' and '>' are applied after the pipes, so they win
 * over them, like in bash.
 * The child only returns from execvp() on failure: it then reports the error
 * and exits, so the shell itself keeps running.
 * Returns the pid of the child, or -1 if fork() failed.
 */
static pid_t start_command(const struct command *command, int input_fd,
                           int output_fd, int unused_fd)
{
    pid_t pid = fork();

    if (pid == -1) {
        perror("fork");
    }
    if (pid == 0) {
        close_fd(unused_fd);
        replace_fd(input_fd, STDIN_FILENO);
        replace_fd(output_fd, STDOUT_FILENO);
        apply_redirections(&command->files);
        execvp(command->argv[0], command->argv);
        perror(command->argv[0]);
        exit(EXIT_FAILURE);
    }
    return pid;
}

/*
 * Start all the commands of a pipeline, each one writing to a pipe read by
 * the next one. They run at the same time: waiting for a command before
 * starting the next one would block as soon as the pipe is full.
 * The shell closes its copies of the pipe ends as soon as the children have
 * them: a reader only sees the end of its input once every copy of the
 * write end is closed.
 * The pids are stored in pids. Returns the number of commands started, less
 * than count if pipe() or fork() failed.
 */
static int start_pipeline(const struct command commands[], int count,
                          pid_t pids[])
{
    int input_fd = NO_FD;
    int started = 0;

    while (started < count) {
        int pipe_fds[] = {NO_FD, NO_FD};

        if (started < count - 1 && pipe(pipe_fds) == -1) {
            perror("pipe");
            break;
        }
        pids[started] = start_command(&commands[started], input_fd,
                                      pipe_fds[PIPE_WRITE],
                                      pipe_fds[PIPE_READ]);
        close_fd(input_fd);
        close_fd(pipe_fds[PIPE_WRITE]);
        input_fd = pipe_fds[PIPE_READ];

        if (pids[started] == -1) {
            break;
        }
        started++;
    }
    close_fd(input_fd);
    return started;
}

/*
 * Run a pipeline (or a single command) and wait for all its commands.
 * The clock is read before the first fork() and after the last waitpid(), so
 * *elapsed_ms is the time taken by the whole pipeline.
 * Returns the status of the last command, like bash, or NO_STATUS if a
 * command could not be started or waited for.
 */
static int execute_pipeline(const struct command commands[], int count,
                            long *elapsed_ms)
{
    pid_t pids[MAX_COMMANDS];
    struct timespec start;
    struct timespec end;
    int status = NO_STATUS;
    int started;
    int i;

    get_time(&start);
    started = start_pipeline(commands, count, pids);

    for (i = 0; i < started; i++) {
        if (waitpid(pids[i], &status, 0) == -1) {
            perror("waitpid");
            status = NO_STATUS;
        }
    }
    get_time(&end);

    *elapsed_ms = elapsed_milliseconds(&start, &end);
    return started == count ? status : NO_STATUS;
}

int main(void)
{
    char line[MAX_COMMAND_SIZE];
    char *words[MAX_ARGUMENTS + 1];
    struct command commands[MAX_COMMANDS];
    int status = NO_STATUS;
    long elapsed_ms = 0;

    display_welcome_message();

    while (1) {
        int word_count;
        int command_count;

        display_prompt(status, elapsed_ms);
        if (read_command(line, sizeof(line)) == -1) {
            /* <ctrl>+d leaves the cursor after the prompt: start a new line. */
            write_message(STDOUT_FILENO, NEWLINE);
            break;
        }

        word_count = split_command(line, words);
        if (word_count == TOO_MANY_ARGUMENTS) {
            write_message(STDERR_FILENO, TOO_MANY_ARGUMENTS_MESSAGE);
            continue;
        }
        /*
         * An empty or blank line just gives the prompt back, like bash, and
         * keeps the status of the last command that was actually run.
         */
        if (word_count == 0) {
            continue;
        }
        command_count = split_pipeline(words, commands);
        if (command_count == SYNTAX_ERROR) {
            write_message(STDERR_FILENO, SYNTAX_ERROR_MESSAGE);
            continue;
        }
        /* In a pipeline, "exit" would only concern a child: not the shell. */
        if (command_count == 1 && is_exit_command(commands[0].argv[0])) {
            break;
        }
        status = execute_pipeline(commands, command_count, &elapsed_ms);
    }

    display_exit_message();
    return EXIT_SUCCESS;
}
