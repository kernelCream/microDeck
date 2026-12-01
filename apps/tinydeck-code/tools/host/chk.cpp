#include "examples.h"
#include <stdio.h>
#include <string.h>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
int main() {
    for (int i = 0; i < NEXAMPLES; i++) {
        lua_State *L = luaL_newstate();
        int r = luaL_loadbuffer(L, EXAMPLES[i].text, strlen(EXAMPLES[i].text), EXAMPLES[i].name);
        printf("%-12s %s\n", EXAMPLES[i].name, r ? lua_tostring(L, -1) : "ok");
        lua_close(L);
    }
}
