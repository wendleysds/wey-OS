#include <time.h>
#include <stdint.h>

static struct tm __buf;

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <time.h>

#define SECS_PER_DAY   86400LL
#define SECS_PER_HOUR  3600LL
#define SECS_PER_MIN   60LL

#define DAYS_0000_TO_1970 719468LL
#define DAYS_PER_ERA      146097LL

static inline int is_leap_year(int64_t year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

struct tm *gmtime_r(const time_t *timer, struct tm *result) {
    if (!timer || !result) return NULL;

    int64_t t = (int64_t)*timer;

    int64_t days = t / SECS_PER_DAY;
    int64_t rem  = t % SECS_PER_DAY;
    if (rem < 0) {
        rem += SECS_PER_DAY;
        days--;
    }

    result->tm_sec  = (int)(rem % SECS_PER_MIN);
    result->tm_min  = (int)((rem / SECS_PER_MIN) % SECS_PER_MIN);
    result->tm_hour = (int)(rem / SECS_PER_HOUR);

    int wday = (int)((days + 4) % 7);
    result->tm_wday = (wday < 0) ? (wday + 7) : wday;

    days += DAYS_0000_TO_1970;
    int64_t era  = (days >= 0 ? days : days - (DAYS_PER_ERA - 1)) / DAYS_PER_ERA;
    uint64_t doe = (uint64_t)(days - era * DAYS_PER_ERA);                       // [0, 146096]
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;       // [0, 399]
    int64_t y    = (int64_t)yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);                     // [0, 365] (1º Mar = 0)
    uint64_t mp  = (5 * doy + 2) / 153;                                         // [0, 11]

    uint64_t d = doy - (153 * mp + 2) / 5 + 1;                                  // [1, 31]
    uint64_t m = mp + (mp < 10 ? 3 : -9);                                       // [1, 12]
    y += (m <= 2);

    int64_t tm_year = y - 1900;
    if (tm_year < INT_MIN || tm_year > INT_MAX) {
        errno = EOVERFLOW;
        return NULL;
    }

    result->tm_year  = (int)tm_year;
    result->tm_mon   = (int)m - 1;
    result->tm_mday  = (int)d;
    result->tm_isdst = 0;

    if (m <= 2) {
        result->tm_yday = (int)(doy - 306);
    } else {
        result->tm_yday = (int)(doy + 59 + is_leap_year(y));
    }

    result->tm_gmtoff = 0;
    result->tm_zone   = "UTC";

    return result;
}

struct tm *gmtime(const time_t *timer) {
    return gmtime_r(timer, &__buf);
}