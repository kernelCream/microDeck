// The machine's sound: coils, rubber and steel, the ball rolling, chimes and the music (core 1, 32 kHz).
#pragma once
namespace sound {
enum Sfx {
    S_FLIP_UP, S_FLIP_DOWN, S_HIT_RAIL, S_HIT_RUBBER, S_HIT_FLIP, S_BALLHIT, S_BUMPER, S_SLING, S_DROP,
    S_DROP_RESET, S_STANDUP, S_HOLE_IN, S_HOLE_OUT, S_SPIN, S_LANE, S_LANES_DONE, S_LAUNCH, S_PULL, S_DRAIN,
    S_SAVE, S_JACKPOT, S_MULTIBALL, S_EXTRA, S_TILT, S_WARN, S_SKILL, S_ORBIT, S_BONUS_TICK, S_LOCK,
    S_MYSTERY, S_START, S_GAMEOVER, S_CLICK, S_SUPER, S_COUNT
};
enum Track { T_OFF, T_ATTRACT, T_PLAY, T_MULTIBALL };
void start();
void play(int sfx, float vol = 1.0f, float pitch = 1.0f);
void roll(float speed, float pan);     // the loudest ball's speed (units/s)
void music(int track);
void volume(int v);                    // 0..10
void music_level(int v);               // 0..10
unsigned busy_us();                    // time spent making sound since the last call (us)
}
