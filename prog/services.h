/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef NS_SERVICES_H
#define NS_SERVICES_H
/* The order of SOURCE's four PNGs. EP's MediaID uses different numbers. */
enum { CD_LOCAL, CD_APPLE, CD_BEATPORT, CD_SPOTIFY, CD_TIDAL };
static inline int cd_service(unsigned media)
{
    switch (media) {
    case 8: return CD_APPLE;
    case 6: return CD_BEATPORT;
    case 11: return CD_SPOTIFY;
    case 7: return CD_TIDAL;
    default: return CD_LOCAL;
    }
}
static inline const char *cd_service_name(int service)
{
    static const char *const names[] = { "", "Apple", "Beatport", "Spotify", "TIDAL" };
    return service >= CD_APPLE && service <= CD_TIDAL ? names[service] : "";
}
#endif
