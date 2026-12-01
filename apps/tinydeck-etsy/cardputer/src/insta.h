#pragma once
#include <Arduino.h>
#include <vector>

// Instagram professional account stats through Meta's Graph API. Works with an
// Instagram-login token (IGAA..., graph.instagram.com, 60 days, refreshed here)
// or a Facebook/system-user token (EAA..., graph.facebook.com).
namespace insta {

// Account insights shown on the Instagram tab, in this order.
enum Metric { M_REACH, M_VIEWS, M_ENGAGED, M_INTERACTIONS, M_LIKES, M_COMMENTS, M_SHARES, M_SAVES, M_LINK_TAPS, M_COUNT };
extern const char* const METRIC_LABELS[M_COUNT];

struct Post {
    String caption;  // first line, trimmed
    String type;     // IMAGE / VIDEO / CAROUSEL_ALBUM
    time_t at = 0;
    long likes = -1, comments = -1;  // -1 = hidden / unknown
};

struct Stats {
    String username, name;
    long followers = -1, follows = -1, media = -1;
    long today[M_COUNT];  // -1 = not available
    long week[M_COUNT];
    long gainedToday = 0, gainedWeek = 0;
    bool haveGained = false;
    time_t countingSince = 0;  // first follower reading we have
    std::vector<Post> posts;
    time_t profileAt = 0, insightsAt = 0, postsAt = 0;
    String error;
    Stats() {
        for (int i = 0; i < M_COUNT; i++) today[i] = week[i] = -1;
    }
};

void begin();          // load follower history (after store::begin)
bool configured();
bool step();           // one slice of background work; true if something changed
void refreshNow();

// Debug: fetch the profile now and describe it in one line.
String probe();

}  // namespace insta
