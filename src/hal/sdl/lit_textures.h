#ifndef OPENTONY_HAL_SDL_LIT_TEXTURES_H
#define OPENTONY_HAL_SDL_LIT_TEXTURES_H

/* The textures that are light sources (weather.md, W4): window grids, lamps, neon and shop signs, traffic lights, a car's headlights. By their texture key
 * (texture_key_hash.h: the names OT_TEXTURE_DUMP writes), both of the game's texture sets: the PC port's ("pc") and the PlayStation's ("psx").
 *
 * Picked by eye from contact sheets of the person's texture dump (scripts/play/w4_litscore.py makes them, with a score that finds candidates). The score alone was tried first and
 * is not the rule: outside New York it picks coins, graffiti, wood and a cream car's parts (the weather plan's Standing facts, W4). A texture the list gets wrong, or lacks, is
 * put right per player in Config\Atmosphere\lit_textures.txt (`+<key>` adds one, `-<key>` takes one off). Only what the game draws in a level is here: New York, Skate Street.
 * Plain C: this file is also compiled into the Visual C++ 6 build. */

static const unsigned long long kLitDefaultKeys[] = {
    /* the PC port's textures */
    0x31ab1788a5158e7dull, /* New York: a hotel's neon sign (the second half) */
    0x3c53d4f0416a19c2ull, /* New York: Coffee Culture's sign */
    0x5979839bdc7a5d8bull, /* New York: pale window panes */
    0x6e59c4e2eafb14e2ull, /* New York: HOT EL neon */
    0x7138a0523db5f304ull, /* Skate Street: a traffic light */
    0x7f012eadc3a2fbc2ull, /* New York: a lamp's glow, gradient */
    0x93ff4b79753e26f7ull, /* New York: PAWN neon */
    0x8cd4e83645adb181ull, /* New York: CLOSED sign */
    0x9e818f1cf38af25bull, /* New York: a lamp shade */
    0xa6fb3418e24ac33aull, /* New York: a taxi's roof sign */
    0xb4bf4a0d154725feull, /* New York: an amber lamp */
    0xbd46657ecba30269ull, /* New York: a train's front, lights on */
    0xbf2ba13f00e33771ull, /* New York: a bulb */
    0xc96fe940fc4117d7ull, /* New York: a window grid */
    0xd38cd8e14d9d9b6bull, /* New York: a glowing ball (a lamp or a car's light) */
    0xe2f67677b0ade7a3ull, /* New York: a window strip */
    0xfbfef832ceffa5a8ull, /* New York: a window */
    /* the PlayStation's */
    0x16210b89d4536f52ull, /* New York: a window grid */
    0x16cecb9c6807cef4ull, /* New York: CLOSED sign */
    0x22f9ef3860b61b51ull, /* New York: JOEY'S sign */
    0x95095ee657cc6480ull, /* New York: a window */
    0xd684c99241fe8855ull, /* New York: a traffic light */
    0xdb1255c82933c3f4ull, /* New York: EXECUTIVE CLEANERS sign */
    0xec0cb7429dd7c72cull, /* New York: SNAK BOY sign */
    0xf115c6517dd00a02ull, /* New York: a window strip */
    0xfe9e7640ccd32ccfull  /* New York: pale window panes */
};

#endif /* OPENTONY_HAL_SDL_LIT_TEXTURES_H */
