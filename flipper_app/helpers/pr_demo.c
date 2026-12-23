/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 T. Corven
 */
#include "pr_demo.h"
#include "../core/pr_protocol.h"

#include <furi.h>

typedef enum {
    DemoHello,
    DemoStat,
    DemoAxon,
    DemoGlasses,
    DemoCradlepoint,
    DemoTello,
    DemoRid,
    DemoHiddenCam,
    DemoFlock,
    DemoPhoneNoise,
    DemoApNoise,
    DemoStaVehicle,
    DemoEmitterCount,
} DemoEmitter;

typedef struct {
    uint32_t period_ms;
    uint32_t phase_ms;
} DemoTiming;

static const DemoTiming demo_timing[DemoEmitterCount] = {
    [DemoHello] = {60000, 0},
    [DemoStat] = {5000, 2500},
    [DemoAxon] = {1000, 1500},
    [DemoGlasses] = {1200, 2500},
    [DemoCradlepoint] = {1500, 3500},
    [DemoTello] = {1100, 4500},
    [DemoRid] = {1000, 5500},
    [DemoHiddenCam] = {1700, 7000},
    [DemoFlock] = {1300, 9000},
    [DemoPhoneNoise] = {700, 500},
    [DemoApNoise] = {900, 800},
    [DemoStaVehicle] = {2000, 6000},
};

struct PrDemo {
    uint32_t due[DemoEmitterCount];
    uint32_t step[DemoEmitterCount];
    uint32_t start_ms;
    bool started;
};

PrDemo* pr_demo_alloc(void) {
    PrDemo* d = malloc(sizeof(PrDemo));
    memset(d, 0, sizeof(PrDemo));
    return d;
}

void pr_demo_free(PrDemo* d) {
    free(d);
}

/* Triangle wave between lo and hi, `period` steps long ("walking closer, then away"). */
static int tri(uint32_t step, int lo, int hi, uint32_t period) {
    uint32_t p = step % period;
    uint32_t half = period / 2;
    uint32_t up = (p < half) ? p : (period - p);
    return lo + (int)(((int32_t)(hi - lo) * (int32_t)up) / (int32_t)half);
}

bool pr_demo_next(PrDemo* d, uint32_t now_ms, char* buf, size_t size) {
    furi_check(d);
    if(!d->started) {
        d->started = true;
        d->start_ms = now_ms;
        for(size_t i = 0; i < DemoEmitterCount; i++) {
            d->due[i] = now_ms + demo_timing[i].phase_ms;
        }
    }

    for(size_t i = 0; i < DemoEmitterCount; i++) {
        if((int32_t)(now_ms - d->due[i]) < 0) continue;
        d->due[i] += demo_timing[i].period_ms;
        uint32_t s = d->step[i]++;
        uint32_t uptime = (now_ms - d->start_ms) / 1000;
        int n = 0;

        switch(i) {
        case DemoHello:
            n = snprintf(buf, size, "$PR,HELLO,demo,Demo,WB");
            break;
        case DemoStat:
            n = snprintf(
                buf, size, "$PR,STAT,%lu,%lu,%lu,0", (unsigned long)uptime,
                (unsigned long)(s * 37 + 12), (unsigned long)(s * 91 + 40));
            break;
        case DemoAxon:
            n = snprintf(
                buf, size, "$PR,BLE,00:25:DF:12:34:56,%d,P,-,-,-", tri(s, -92, -52, 40));
            break;
        case DemoGlasses:
            n = snprintf(
                buf, size, "$PR,BLE,6A:11:22:33:44:55,%d,R,0D53,FD5F,Ray-Ban Meta",
                tri(s, -88, -58, 30));
            break;
        case DemoCradlepoint:
            n = snprintf(
                buf, size, "$PR,WAP,00:30:44:AA:BB:CC,%d,6,IBR900-1a2b,-", tri(s, -85, -60, 24));
            break;
        case DemoTello:
            n = snprintf(
                buf, size, "$PR,WAP,60:60:1F:AA:BB:CC,%d,6,TELLO-ABC123,263712",
                tri(s, -80, -45, 20));
            break;
        case DemoRid: {
            /* drone flying a slow loop ~ 30 m wide, operator standing still */
            int dlat = tri(s, 0, 4000, 40);
            int dlon = tri(s + 10, 0, 6000, 60);
            n = snprintf(
                buf, size,
                "$PR,RID,5A:01:02:03:04:05,%d,B,1581F5FKD229400000,%ld,%ld,%d,407120000,-740050000",
                tri(s, -86, -62, 36), (long)(407128000 + dlat), (long)(-740060000 + dlon),
                (int)(60 + tri(s, 0, 60, 50)));
            break;
        }
        case DemoHiddenCam:
            n = snprintf(
                buf, size, "$PR,WAP,E0:51:63:01:02:03,%d,11,HDWIFICAM-7F21,-", tri(s, -90, -65, 28));
            break;
        case DemoFlock:
            n = snprintf(
                buf, size, "$PR,BLE,70:C9:4E:AA:BB:01,%d,P,-,-,Flock-1A2B", tri(s, -95, -70, 32));
            break;
        case DemoPhoneNoise: {
            /* non-matching random-address phones / earbuds */
            static const char* const noise[] = {
                "$PR,BLE,5E:12:34:56:78:9A,%d,R,004C,-,-",
                "$PR,BLE,7B:AA:10:20:30:40,%d,R,0006,-,-",
                "$PR,BLE,44:55:66:77:88:99,%d,P,-,180F,Fitness Band",
            };
            n = snprintf(buf, size, noise[s % 3], tri(s, -90, -60, 14));
            break;
        }
        case DemoApNoise: {
            static const char* const noise[] = {
                "$PR,WAP,34:12:98:00:11:22,%d,1,HomeNetwork,-",
                "$PR,WAP,C8:3A:35:44:55:66,%d,11,CoffeeShop_Guest,-",
                "$PR,WAP,F0:9F:C2:77:88:99,%d,6,-,-",
            };
            n = snprintf(buf, size, noise[s % 3], tri(s, -88, -55, 18));
            break;
        }
        case DemoStaVehicle:
            n = snprintf(
                buf, size, "$PR,STA,50:13:9D:11:22:33,%d,6,00:30:44:AA:BB:CC", tri(s, -85, -62, 24));
            break;
        default:
            break;
        }
        if(n <= 0 || (size_t)n >= size) continue;
        if(pr_protocol_seal_line(buf, size) == 0) continue;
        /* strip the trailing '\n' appended by seal_line: the parser wants a bare line */
        size_t len = strlen(buf);
        while(len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
        return true;
    }
    return false;
}
