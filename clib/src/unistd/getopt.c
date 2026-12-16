#include <unistd.h>
#include <stdio.h>
#include <string.h>

char *optarg = NULL;
int optind = 1;
int opterr = 1;
int optopt = '?';

static char *nextchar = NULL;

int getopt(int argc, char * const argv[], const char *optstring) {
    if (optind == 0) {
        optind = 1;
        optarg = NULL;
        optopt = '?';
        nextchar = NULL;
    }

    if (nextchar == NULL || *nextchar == '\0') {
        if (optind >= argc || argv[optind] == NULL ||
            argv[optind][0] != '-' || argv[optind][1] == '\0') {
            optarg = NULL;
            nextchar = NULL;
            return -1;
        }

        if (strcmp(argv[optind], "--") == 0) {
            optind++;
            optarg = NULL;
            nextchar = NULL;
            return -1;
        }

        nextchar = argv[optind] + 1;
    }

    char c = *nextchar++;
    optopt = c;

    const char *p = (*optstring == ':') ? optstring + 1 : optstring;
    const char *match = strchr(p, c);

    if (match == NULL || c == ':') {
        if (opterr && *optstring != ':') {
            fprintf(stderr, "%s: invalid option -- '%c'\n", argv[0], c);
        }
        if (*nextchar == '\0') {
            optind++;
            nextchar = NULL;
        }
        optarg = NULL;
        return '?';
    }

    if (match[1] == ':') {
        if (*nextchar != '\0') {
            optarg = nextchar;
            optind++;
            nextchar = NULL;
        } else if (optind + 1 < argc) {
            optarg = argv[optind + 1];
            optind += 2;
            nextchar = NULL;
        } else {
            if (opterr && *optstring != ':') {
                fprintf(stderr, "%s: option requires an argument -- '%c'\n", argv[0], c);
            }
            optind++;
            optarg = NULL;
            nextchar = NULL;
            return (*optstring == ':') ? ':' : '?';
        }
    } else {
        optarg = NULL;
        if (*nextchar == '\0') {
            optind++;
            nextchar = NULL;
        }
    }

    return c;
}
