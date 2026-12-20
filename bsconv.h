// Pure AD -> BS conversion, no Windows dependencies (so it can be unit-tested anywhere).
#pragma once
#include "data.h"

// Days since 1970-01-01 for a Gregorian date (Howard Hinnant's algorithm).
static inline long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Returns true on success. Fails (false) if the date is outside the table.
static inline bool ad_to_bs(int y, int m, int d, int *by, int *bm, int *bd) {
    long diff = days_from_civil(y, m, d) -
                days_from_civil(ANCHOR_AD_Y, ANCHOR_AD_M, ANCHOR_AD_D);
    if (diff < 0) return false;
    for (int yi = 0; yi < BS_YEAR_COUNT; yi++) {
        for (int mi = 0; mi < 12; mi++) {
            if (diff < BS_DAYS[yi][mi]) {
                *by = BS_START_YEAR + yi; *bm = mi + 1; *bd = (int)diff + 1;
                return true;
            }
            diff -= BS_DAYS[yi][mi];
        }
    }
    return false;
}
