# Needs a C compiler and the Vulkan and OpenXR headers.
CC ?= cc
CFLAGS ?= -O2 -g
KIT := third_party/handskit
CAMKIT := third_party/camkit/src/ck_math.c third_party/camkit/src/ck_fov.c
INCLUDES := -Isrc -Ithird_party/pengvin -Ithird_party/camkit/include -I$(KIT)/include/handskit
FLAGS := -std=c17 -Wall -Wextra -Wno-unknown-pragmas -Werror $(INCLUDES)
OLD_LIBM := -include src/old_libm.h
MODULE := build/pengvin-vr/libpengvin_vr.so
CODE := src/module.c src/frame_tap.c src/screen.c src/runtime.c src/camera.c src/head.c src/view.c src/reload.c src/controllers.c src/weapon.c \
    src/play.c src/pad.c src/aim.c src/aim_core.c src/body.c src/look.c src/arms.c src/own_hands.c src/limb.c src/fists.c src/struck.c src/guns.c src/hands.c src/scene.c src/paint.c src/draw.c $(CAMKIT)
HANDSKIT := build/handskit/handskit.a
SOURCES := $(CODE) $(wildcard src/*.h third_party/camkit/include/camkit/*.h) third_party/pengvin/pengvin_mod.h $(HANDSKIT)
, := ,
BUILD = $(CC) $(FLAGS) $(CFLAGS) $(OLD_LIBM) -fPIC -shared -fvisibility=hidden -Wl,-z,defs

# The folder to put in PengVIn's mods folder. `make glasses` adds the glasses' service to it.
# The licences go with it: this mod's own, and those of what is built into the library.
NOTICES := LICENSE licences/handskit-LICENSE licences/camkit-LICENSE licences/cgltf-LICENSE licences/pengvin-mod-interface-LICENSE
all: $(MODULE) $(addprefix build/pengvin-vr/,mod.toml start-headset.sh gloves/glove-v1.1_left.glb gloves/glove-v1.1_right.glb gloves/LICENSE $(NOTICES))

$(MODULE): $(SOURCES)
	mkdir -p $(@D)
	$(BUILD) -o $@ $(CODE) $(HANDSKIT) -lpthread -lm

# HandsKit as it is.
KIT_PARTS := $(addprefix $(KIT)/,src/hk_capsule.c src/hk_gltf.c src/hk_grip.c src/hk_joints.c src/hk_nearfield.c src/hk_skin.c thirdparty/cgltf/cgltf.c)
KIT_OBJECTS := $(KIT_PARTS:$(KIT)/%.c=build/handskit/%.o)
build/handskit/%.o: $(KIT)/%.c $(wildcard $(KIT)/src/*.h $(KIT)/include/handskit/*.h $(KIT)/thirdparty/cgltf/*.h) src/old_libm.h
	mkdir -p $(@D)
	$(CC) -std=c99 -O2 -g -fPIC -fvisibility=hidden -ffp-contract=off $(OLD_LIBM) -I$(KIT)/include/handskit -I$(KIT)/src -I$(KIT)/thirdparty/cgltf -c -o $@ $<
$(HANDSKIT): $(KIT_OBJECTS)
	ar rcs $@ $^

build/pengvin-vr/%: %
	mkdir -p $(@D)
	cp -p $< $@

build/pengvin-vr/licences/handskit-LICENSE: $(KIT)/LICENSE
build/pengvin-vr/licences/camkit-LICENSE: third_party/camkit/LICENSE
build/pengvin-vr/licences/cgltf-LICENSE: $(KIT)/thirdparty/cgltf/LICENSE
build/pengvin-vr/licences/pengvin-mod-interface-LICENSE: third_party/pengvin/LICENSE
build/pengvin-vr/licences/%:
	mkdir -p $(@D)
	cp -p $< $@

# Built in a container of an older system, so that it runs on every newer one.
glasses:
	podman run --rm --cgroups=disabled -e DEBIAN_FRONTEND=noninteractive -v $(CURDIR):/w docker.io/library/ubuntu:24.04 \
	    bash -c 'apt-get -qq update && apt-get -qq install -y --no-install-recommends $$(cat /w/glasses/ubuntu-24.04-packages.txt) \
	    > /dev/null && /w/glasses/build.sh /w/build/glasses-work /w/build/pengvin-vr/glasses'

clean:
	rm -rf build
.PHONY: all glasses clean
