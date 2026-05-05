# ── R36 Ultra Game Builder ────────────────────────────────────────────────────
# M4 Mac → R36 Ultra (ArkOS4Clone, aarch64 Linux)
#
# SETUP (one time):
#   1. brew install docker  (or install Docker Desktop)
#   2. docker build -t r36-builder .
#   3. Set DEVICE_IP below
#
# USAGE:
#   make build GAME=pong     # compile pong.cpp → binary
#   make run   GAME=pong     # compile + deploy + run on device
#   make deploy GAME=pong    # scp binary to device (no run)
#   make ssh                 # open shell on device
#   make log                 # tail /dev/tty1 (game debug output)
# ─────────────────────────────────────────────────────────────────────────────

DEVICE_IP  ?= 192.168.1.XXX     # ← set your R36 Ultra's IP here
DEVICE_USER = ark
DEVICE_PASS = ark
REMOTE_DIR  = /home/ark/dev
GAME        ?= pong
CXX_FLAGS   = -std=c++17 -O2 -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm

DEVICE = $(DEVICE_USER)@$(DEVICE_IP)
SSH    = ssh -o StrictHostKeyChecking=no $(DEVICE)
SCP    = scp -o StrictHostKeyChecking=no

# ── Why Docker and not a cross-compiler? ─────────────────────────────────────
# M4 Mac is ARM64. Docker on M4 runs arm64/linux containers NATIVELY (no QEMU).
# So a plain Ubuntu container compiles native aarch64 Linux binaries — identical
# architecture to the R36 Ultra. Zero cross-compilation complexity.
# ─────────────────────────────────────────────────────────────────────────────

.PHONY: build deploy run ssh log clean image

## Build binary inside Docker container
build: $(GAME).cpp
	@echo "→ Compiling $(GAME).cpp inside arm64 Linux container..."
	docker run --rm --platform linux/arm64 \
		-v "$(PWD)":/src \
		r36-builder \
		bash -c "cd /src && g++ $(CXX_FLAGS) $(GAME).cpp -o $(GAME)"
	@echo "✓ Binary: ./$(GAME)"

## Deploy binary to device via scp
deploy: build
	@echo "→ Copying $(GAME) to $(DEVICE):$(REMOTE_DIR)/"
	$(SCP) $(GAME) $(DEVICE):$(REMOTE_DIR)/$(GAME)
	@echo "✓ Deployed"

## Deploy + run on device (stops ES, runs game, restarts ES)
run: deploy
	@echo "→ Running on device..."
	$(SSH) "sudo systemctl stop emulationstation; \
	        SDL_VIDEODRIVER=kmsdrm $(REMOTE_DIR)/$(GAME); \
	        sudo systemctl start emulationstation"

## Open SSH shell
ssh:
	ssh $(DEVICE)

## Watch debug output (game logs to /dev/tty1)
log:
	$(SSH) "tail -f /dev/tty1"

## Compile only (no Docker — use if you SSH-compile on device)
remote-build:
	@echo "→ Compiling on device..."
	$(SSH) "cd $(REMOTE_DIR) && g++ -std=c++17 $(GAME).cpp -o $(GAME) -lSDL2 -lSDL2_ttf -lSDL2_mixer -lm"

## Sync source files to device (for remote-build workflow)
sync:
	rsync -avz --include="*.cpp" --include="*.h" --exclude="*" \
		./ $(DEVICE):$(REMOTE_DIR)/

## Build Docker image (run once)
image:
	docker build -t r36-builder .

clean:
	rm -f $(GAME)