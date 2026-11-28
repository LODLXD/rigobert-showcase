#include "sun.h"

#include <math.h>

// Klassischer Algorithmus aus "Almanac for Computers" (1990). Rechnet in
// UTC-Dezimalstunden; Zeitzone/Sommerzeit wird erst beim Vergleich mit der
// lokalen Uhrzeit beruecksichtigt. Gegen eine unabhaengige NOAA-Berechnung
// geprueft (Abweichung < 1 Minute, siehe test/test_sun.c).

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SUN_ZENITH_OFFICIAL 90.833

static int day_of_year(int year, int month, int day)
{
    static const int cumulative_days[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    bool leap = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    int doy = cumulative_days[month - 1] + day;
    if (leap && month > 2) {
        doy += 1;
    }
    return doy;
}

// Tage seit 1970-01-01 fuer ein (proleptisch gregorianisches) Datum.
// Algorithmus nach Howard Hinnant ("chrono-Compatible Low-Level Date
// Algorithms"), oeffentlich dokumentiert und weit verbreitet.
static long long days_from_civil(int y, int m, int d)
{
    y -= (m <= 2) ? 1 : 0;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy_ = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy_;
    return era * 146097LL + (long long)doe - 719468LL;
}

// Gibt Sonnenauf-/untergang in UTC-Dezimalstunden zurueck, NAN wenn die
// Sonne an diesem Tag/Ort nicht auf-/untergeht.
static double calc_sun_event_utc(int doy, double lat, double lon, bool sunrise)
{
    double lng_hour = lon / 15.0;
    double t = sunrise ? (doy + ((6.0 - lng_hour) / 24.0))
                        : (doy + ((18.0 - lng_hour) / 24.0));

    double M = (0.9856 * t) - 3.289;

    double L = M + (1.916 * sin(M * M_PI / 180.0)) + (0.020 * sin(2 * M * M_PI / 180.0)) + 282.634;
    L = fmod(L, 360.0);
    if (L < 0) L += 360.0;

    double RA = atan(0.91764 * tan(L * M_PI / 180.0)) * 180.0 / M_PI;
    RA = fmod(RA, 360.0);
    if (RA < 0) RA += 360.0;

    double L_quadrant  = floor(L / 90.0) * 90.0;
    double RA_quadrant = floor(RA / 90.0) * 90.0;
    RA = (RA + (L_quadrant - RA_quadrant)) / 15.0;

    double sinDec = 0.39782 * sin(L * M_PI / 180.0);
    double cosDec = cos(asin(sinDec));

    double cosH = (cos(SUN_ZENITH_OFFICIAL * M_PI / 180.0) - (sinDec * sin(lat * M_PI / 180.0)))
                  / (cosDec * cos(lat * M_PI / 180.0));

    if (cosH > 1.0 || cosH < -1.0) {
        return NAN;
    }

    double H = sunrise ? (360.0 - acos(cosH) * 180.0 / M_PI)
                        : (acos(cosH) * 180.0 / M_PI);
    H = H / 15.0;

    double T = H + RA - (0.06571 * t) - 6.622;

    double UT = fmod(T - lng_hour, 24.0);
    if (UT < 0) UT += 24.0;

    return UT;
}

bool sun_compute_events(int year, int month, int day, double lat, double lon,
                        int32_t open_offset_min, int32_t close_offset_min,
                        time_t *out_sunrise, time_t *out_sunset)
{
    int doy = day_of_year(year, month, day);

    double sunrise_h = calc_sun_event_utc(doy, lat, lon, true);
    double sunset_h  = calc_sun_event_utc(doy, lat, lon, false);

    if (isnan(sunrise_h) || isnan(sunset_h)) {
        return false;
    }

    long long day_epoch = days_from_civil(year, month, day) * 86400LL;

    *out_sunrise = (time_t)(day_epoch + (long long)llround(sunrise_h * 3600.0) + (open_offset_min * 60LL));
    *out_sunset  = (time_t)(day_epoch + (long long)llround(sunset_h * 3600.0) + (close_offset_min * 60LL));
    return true;
}
