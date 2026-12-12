#include <time.h>
#include <stdio.h>
#include <stddef.h>

static const char *const __days_abbrev[] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

static const char *const __days_full[] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};

static const char *const __months_abbrev[] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", 
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

static const char *const __months_full[] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

static int append_fmt(char **out, size_t *rem, const char *fmt, ...) {
    if (*rem <= 1) return -1;

    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(*out, *rem, fmt, args);
    va_end(args);

    if (written < 0 || (size_t)written >= *rem) {
        return -1;
    }

    *out += written;
    *rem -= written;
    return 0;
}

static int append_char(char **out, size_t *rem, char c) {
    if (*rem <= 1) return -1;
    **out = c;
    (*out)++;
    (*rem)--;
    return 0;
}

size_t strftime(char *s, size_t max, const char *format, const struct tm *tm) {
    if (!s || max == 0 || !format || !tm) return 0;

    char *out = s;
    size_t rem = max;

    while (*format) {
        if (*format != '%') {
            if (append_char(&out, &rem, *format++) < 0) goto overflow;
            continue;
        }

        format++;
        if (!*format) {
            if (append_char(&out, &rem, '%') < 0) goto overflow;
            break;
        }

        int err = 0;
        switch (*format) {
            case 'Y':
                err = append_fmt(&out, &rem, "%04d", tm->tm_year + 1900);
                break;
            case 'y': {
                int year = (tm->tm_year + 1900) % 100;
                if (year < 0) year = -year;
                err = append_fmt(&out, &rem, "%02d", year);
                break;
            }
            case 'm':
                err = append_fmt(&out, &rem, "%02d", tm->tm_mon + 1);
                break;
            case 'd':
                err = append_fmt(&out, &rem, "%02d", tm->tm_mday);
                break;
            case 'e':
                err = append_fmt(&out, &rem, "%2d", tm->tm_mday);
                break;
            case 'j':
                err = append_fmt(&out, &rem, "%03d", tm->tm_yday + 1);
                break;
            case 'F':
                err = append_fmt(&out, &rem, "%04d-%02d-%02d",
                                 tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
                break;
            case 'H':
                err = append_fmt(&out, &rem, "%02d", tm->tm_hour);
                break;
            case 'I': {
                int hour12 = tm->tm_hour % 12;
                err = append_fmt(&out, &rem, "%02d", (hour12 == 0) ? 12 : hour12);
                break;
            }
            case 'M':
                err = append_fmt(&out, &rem, "%02d", tm->tm_min);
                break;
            case 'S':
                err = append_fmt(&out, &rem, "%02d", tm->tm_sec);
                break;
            case 'T':
                err = append_fmt(&out, &rem, "%02d:%02d:%02d",
                                 tm->tm_hour, tm->tm_min, tm->tm_sec);
                break;
            case 'a':
                if (tm->tm_wday >= 0 && tm->tm_wday <= 6)
                    err = append_fmt(&out, &rem, "%s", __days_abbrev[tm->tm_wday]);
                break;
            case 'A':
                if (tm->tm_wday >= 0 && tm->tm_wday <= 6)
                    err = append_fmt(&out, &rem, "%s", __days_full[tm->tm_wday]);
                break;
            case 'b':
            case 'h':
                if (tm->tm_mon >= 0 && tm->tm_mon <= 11)
                    err = append_fmt(&out, &rem, "%s", __months_abbrev[tm->tm_mon]);
                break;
            case 'B':
                if (tm->tm_mon >= 0 && tm->tm_mon <= 11)
                    err = append_fmt(&out, &rem, "%s", __months_full[tm->tm_mon]);
                break;
            case 'p':
                err = append_fmt(&out, &rem, "%s", (tm->tm_hour >= 12) ? "PM" : "AM");
                break;
            case 'z': {
                long offset = tm->tm_gmtoff;
                char sign = (offset < 0) ? '-' : '+';
                if (offset < 0) offset = -offset;

                int hours = (int)(offset / 3600);
                int mins  = (int)((offset % 3600) / 60);
                err = append_fmt(&out, &rem, "%c%02d%02d", sign, hours, mins);
                break;
            }
            case 'n':
                err = append_char(&out, &rem, '\n');
                break;
            case 't':
                err = append_char(&out, &rem, '\t');
                break;
            case '%':
                err = append_char(&out, &rem, '%');
                break;
            default:
                err = append_fmt(&out, &rem, "%%%c", *format);
                break;
        }

        if (err < 0) goto overflow;
        format++;
    }

    *out = '\0';
    return (size_t)(out - s);

overflow:
    *s = '\0';
    return 0;
}