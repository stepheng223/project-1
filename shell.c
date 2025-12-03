/*
 * Quash Shell - Full Implementation
 * Stephen Ganthier
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>

#define MAX_INPUT 1024
#define MAX_TOKENS 100

extern char **environ;

volatile pid_t current_child = 0; // foreground process pid

// ------------------------ TOKENIZER ------------------------
int tokenize(char *input, char *tokens[]) {
    int count = 0;
    char *tok = strtok(input, " \t\n");

    while (tok && count < MAX_TOKENS - 1) {

        // Environment variable expansion
        if (tok[0] == '$') {
            char *env = getenv(tok + 1);
            tokens[count++] = env ? env : "";
        } else {
            tokens[count++] = tok;
        }

        tok = strtok(NULL, " \t\n");
    }

    tokens[count] = NULL;
    return count;
}

// ------------------------ BUILT-IN DETECTOR ------------------------
int is_builtin(char *cmd) {
    return (
        strcmp(cmd, "cd") == 0 ||
        strcmp(cmd, "pwd") == 0 ||
        strcmp(cmd, "echo") == 0 ||
        strcmp(cmd, "env") == 0 ||
        strcmp(cmd, "setenv") == 0 ||
        strcmp(cmd, "exit") == 0
    );
}

// ------------------------ BUILT-IN HANDLER ------------------------
void run_builtin(char *tokens[], int count) {
    if (strcmp(tokens[0], "cd") == 0) {
        if (count > 1) chdir(tokens[1]);
        else chdir(getenv("HOME"));
    }

    else if (strcmp(tokens[0], "pwd") == 0) {
        char cwd[1024];
        getcwd(cwd, sizeof(cwd));
        printf("%s\n", cwd);
    }

    else if (strcmp(tokens[0], "echo") == 0) {
        for (int i = 1; i < count; i++)
            printf("%s ", tokens[i]);
        printf("\n");
    }

    else if (strcmp(tokens[0], "env") == 0) {
        if (count == 1) {
            for (char **env = environ; *env; env++)
                printf("%s\n", *env);
        } else {
            char *val = getenv(tokens[1]);
            if (val) printf("%s\n", val);
        }
    }

    else if (strcmp(tokens[0], "setenv") == 0) {
        if (count < 3) printf("Usage: setenv VAR VALUE\n");
        else setenv(tokens[1], tokens[2], 1);
    }

    else if (strcmp(tokens[0], "exit") == 0) {
        exit(0);
    }
}

// ------------------------ SIGINT: CTRL-C HANDLER ------------------------
void sigint_handler(int sig) {
    if (current_child != 0) {
        kill(current_child, SIGKILL);
        write(STDOUT_FILENO, "\n", 1);
    } else {
        write(STDOUT_FILENO, "\n", 1);
    }
}

// ------------------------ REDIRECTION PARSER ------------------------
void handle_redirection(char *tokens[], int *tok_count) {
    for (int i = 0; i < *tok_count; i++) {

        if (strcmp(tokens[i], ">") == 0 && i + 1 < *tok_count) {
            int fd = open(tokens[i+1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
            dup2(fd, STDOUT_FILENO);
            close(fd);
            tokens[i] = NULL;
            *tok_count = i;
            return;
        }

        if (strcmp(tokens[i], "<") == 0 && i + 1 < *tok_count) {
            int fd = open(tokens[i+1], O_RDONLY);
            dup2(fd, STDIN_FILENO);
            close(fd);
            tokens[i] = NULL;
            *tok_count = i;
            return;
        }
    }
}

// ------------------------ PIPE HANDLER ------------------------
int contains_pipe(char *tokens[], int count) {
    for (int i = 0; i < count; i++)
        if (strcmp(tokens[i], "|") == 0)
            return i;
    return -1;
}

void run_pipe(char *tokens[], int pipe_index, int count) {
    tokens[pipe_index] = NULL;

    char **left = tokens;
    char **right = &tokens[pipe_index + 1];

    int fd[2];
    pipe(fd);

    pid_t left_pid = fork();

    if (left_pid == 0) {
        close(fd[0]);
        dup2(fd[1], STDOUT_FILENO);
        close(fd[1]);
        execvp(left[0], left);
        perror("execvp pipe-left failed");
        exit(1);
    }

    pid_t right_pid = fork();
    if (right_pid == 0) {
        close(fd[1]);
        dup2(fd[0], STDIN_FILENO);
        close(fd[0]);
        execvp(right[0], right);
        perror("execvp pipe-right failed");
        exit(1);
    }

    close(fd[0]);
    close(fd[1]);
    waitpid(left_pid, NULL, 0);
    waitpid(right_pid, NULL, 0);
}

// ------------------------ MAIN SHELL LOOP ------------------------
int main() {
    signal(SIGINT, sigint_handler);

    while (1) {
        // ---- prompt ----
        char cwd[1024];
        getcwd(cwd, sizeof(cwd));
        printf("%s> ", cwd);
        fflush(stdout);

        // ---- read input ----
        char input[MAX_INPUT];
        if (!fgets(input, sizeof(input), stdin))
            continue;

        // ---- tokenize ----
        char *tokens[MAX_TOKENS];
        int tok_count = tokenize(input, tokens);
        if (tok_count == 0) continue;

        // ---- built-in ----
        if (is_builtin(tokens[0])) {
            run_builtin(tokens, tok_count);
            continue;
        }

        // ---- background ? ----
        int background = 0;
        if (strcmp(tokens[tok_count - 1], "&") == 0) {
            background = 1;
            tokens[tok_count - 1] = NULL;
            tok_count--;
        }

        // ---- pipe? ----
        int pipe_index = contains_pipe(tokens, tok_count);
        if (pipe_index != -1) {
            run_pipe(tokens, pipe_index, tok_count);
            continue;
        }

        // ---- fork ----
        pid_t pid = fork();

        if (pid == 0) {
            // CHILD
            handle_redirection(tokens, &tok_count);

            execvp(tokens[0], tokens);
            perror("execvp failed");
            exit(1);
        }

        // ---- PARENT ----
        if (!background) {
            current_child = pid;

            alarm(10);
            waitpid(pid, NULL, 0);
            alarm(0);

            current_child = 0;
        }
    }

    return 0;
}
