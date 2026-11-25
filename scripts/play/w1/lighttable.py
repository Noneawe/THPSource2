"""Weather W1 step 6: the game's light records (static data 0x0053db80 + 0x34 * n, 13 dwords: nine shorts of light matrix, nine of colour matrix, three words of back colour)
read from the retail executable. The skater's source pointer (+0x31e0) is 0x0053db10 or 0x0053db80 + 0x34 * slot (world_skater.cpp); objects of level 10 and up (not 13) load
0x0053db80 + 0x34 * level (render_scene.cpp render_model)."""
import struct
import pefile

pe = pefile.PE("build/disc/files/SETUP/data/THawk2.nocd.exe")
base = pe.OPTIONAL_HEADER.ImageBase


def read(va, size):
    return pe.get_data(va - base, size)


NAMES = ["Hangar", "School II", "Marseille", "New York City", "Venice Beach", "Skate Street", "Philadelphia", "The Bullring", "Chopper Drop", "Skatepark Heaven", "Downhill Jam",
         "Skate Park", "Warehouse", "(13)", "(14)"]
for n in range(-4, 15):
    va = 0x0053db80 + 0x34 * n if n >= 0 else 0x0053db10 + 0x34 * (n + 4) if n == -4 else None
    if va is None:
        continue
    d = read(va, 0x34)
    light = struct.unpack_from("<9h", d, 0)
    colour = struct.unpack_from("<9h", d, 0x14)
    back = struct.unpack_from("<3i", d, 0x28)
    name = NAMES[n] if n >= 0 else "0x0053db10 (skater default)"
    print(f"{n:3} {name:28} light rows {light[0:3]} {light[3:6]} {light[6:9]}  colour rows {colour[0:3]} {colour[3:6]} {colour[6:9]}  back {back}")
