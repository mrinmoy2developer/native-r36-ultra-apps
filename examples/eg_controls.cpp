#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include <fstream>
#include <string>

int main() {
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
    TTF_Init();
    Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 2048);

    // Load a sound — replace with actual path
    Mix_Chunk* sound = Mix_LoadWAV("/roms/beep.wav");

    SDL_Window* win = SDL_CreateWindow("", 0, 0, 720, 720, SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, 0);
    TTF_Font* font = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 36);

    // Open first joystick
    SDL_Joystick* joy = nullptr;
    if (SDL_NumJoysticks() > 0) {
        joy = SDL_JoystickOpen(0);
    }

    std::ofstream tty("/dev/tty1");
    tty << "Joysticks found: " << SDL_NumJoysticks() << "\n";
    if (joy) tty << "Opened: " << SDL_JoystickName(joy) << "\n";

    std::string lastButton = "Press a button...";
    bool running = true;
    SDL_Event e;

    while (running) {
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_QUIT:
                    running = false;
                    break;

                case SDL_JOYBUTTONDOWN:
                    lastButton = "Button pressed: " + std::to_string(e.jbutton.button);
                    tty << lastButton << "\n";
                    if (sound) Mix_PlayChannel(-1, sound, 0);
                    // Common R36 mappings:
                    // 0=B, 1=A, 2=X, 3=Y
                    // 4=L1, 5=R1, 6=L2, 7=R2
                    // 8=Select, 9=Start
                    if (e.jbutton.button == 9) running = false; // Start to quit
                    break;

                case SDL_JOYAXISMOTION:
                    if (abs(e.jaxis.value) > 8000) { // deadzone
                        lastButton = "Axis " + std::to_string(e.jaxis.axis)
                                   + ": " + std::to_string(e.jaxis.value);
                        tty << lastButton << "\n";
                    }
                    break;

                case SDL_JOYHATMOTION:
                    lastButton = "DPad: " + std::to_string(e.jhat.value);
                    // values: 1=up,2=right,4=down,8=left
                    tty << lastButton << "\n";
                    break;
            }
        }

        // Render current state
        SDL_SetRenderDrawColor(ren, 0, 0, 50, 255);
        SDL_RenderClear(ren);

        SDL_Color white = {255, 255, 255, 255};
        SDL_Surface* surf = TTF_RenderText_Blended(font, lastButton.c_str(), white);
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        SDL_Rect dst = {50, 300, surf->w, surf->h};
        SDL_RenderCopy(ren, tex, NULL, &dst);
        SDL_FreeSurface(surf);
        SDL_DestroyTexture(tex);

        SDL_RenderPresent(ren);
        SDL_Delay(16); // ~60fps
    }

    if (joy) SDL_JoystickClose(joy);
    if (sound) Mix_FreeChunk(sound);
    Mix_CloseAudio();
    TTF_CloseFont(font);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    Mix_Quit();
    TTF_Quit();
    SDL_Quit();
    tty.close();
}
