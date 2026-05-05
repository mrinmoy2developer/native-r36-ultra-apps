#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <fstream>
int main() {
    SDL_Init(SDL_INIT_VIDEO);
    std::ofstream tty("/dev/tty1");
    tty << "Video driver: " << SDL_GetCurrentVideoDriver() << "\n";
    TTF_Init();

    // SDL_Window* win = SDL_CreateWindow("",
    //     SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
    //     640, 480, SDL_WINDOW_FULLSCREEN);
    SDL_Window* win = SDL_CreateWindow("",
        0, 0,
        640, 480, SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, 0);

    // Replace with path from your find command above
    TTF_Font* font = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 50);

    SDL_Color white = {100, 255, 155, 255};
    SDL_Surface* surf = TTF_RenderText_Blended(font, "Hello from R36 Ultra!Mrinmoy Banik", white);
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);

    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);

    SDL_Rect dst = {50, 200, surf->w, surf->h};
    SDL_RenderCopy(ren, tex, NULL, &dst);
    SDL_RenderPresent(ren);

    SDL_Delay(5000); // show for 5 seconds

    SDL_FreeSurface(surf);
    SDL_DestroyTexture(tex);
    TTF_CloseFont(font);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();
}
