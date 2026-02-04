#include <cstdio>
#include <iostream>

#include <SDL2/SDL.h>

#include "Emulation/Controller.hpp"
#include "SMB/SMBEngine.hpp"
#include "Util/Video.hpp"

#include "Configuration.hpp"
#include "Constants.hpp"

#include<stdio.h>

uint8_t* romImage;
static SDL_Window* window;
static SDL_Renderer* renderer;
static SDL_Texture* texture;
static SDL_Texture* scanlineTexture;
static SMBEngine* smbEngine = nullptr;
static uint32_t renderBuffer[RENDER_WIDTH * RENDER_HEIGHT];


static int level = 0;

/**
 * Load the Super Mario Bros. ROM image.
 */
static bool loadRomImage()
{
    FILE* file = fopen(Configuration::getRomFileName().c_str(), "r");
    if (file == NULL)
    {
        std::cout << "Failed to open the file \"" << Configuration::getRomFileName() << "\". Exiting.\n";
        return false;
    }

    // Find the size of the file
    fseek(file, 0L, SEEK_END);
    size_t fileSize = ftell(file);
    fseek(file, 0L, SEEK_SET);

    // Read the entire file into a buffer
    romImage = new uint8_t[fileSize];
    fread(romImage, sizeof(uint8_t), fileSize, file);
    fclose(file);

    return true;
}

/**
 * SDL Audio callback function.
 */
static void audioCallback(void* userdata, uint8_t* buffer, int len)
{
    if (smbEngine != nullptr)
    {
        smbEngine->audioCallback(buffer, len);
    }
}

/**
 * Initialize libraries for use.
 */
static bool initialize(bool video)
{
    // Load the configuration
    //
    Configuration::initialize(CONFIG_FILE_NAME);

    // Load the SMB ROM image
		if (!loadRomImage())
		{
				return false;
		}

		if(video){
			// Initialize SDL
			if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0)
			{
					std::cout << "SDL_Init() failed during initialize(): " << SDL_GetError() << std::endl;
					return false;
			}

			// Create the window
			window = SDL_CreateWindow(APP_TITLE,
																SDL_WINDOWPOS_UNDEFINED,
																SDL_WINDOWPOS_UNDEFINED,
																RENDER_WIDTH * Configuration::getRenderScale(),
																RENDER_HEIGHT * Configuration::getRenderScale(),
																0);
			if (window == nullptr)
			{
					std::cout << "SDL_CreateWindow() failed during initialize(): " << SDL_GetError() << std::endl;
					return false;
			}

			// Setup the renderer and texture buffer
			renderer = SDL_CreateRenderer(window, -1, (Configuration::getVsyncEnabled() ? SDL_RENDERER_PRESENTVSYNC : 0) | SDL_RENDERER_ACCELERATED);
			if (renderer == nullptr)
			{
					std::cout << "SDL_CreateRenderer() failed during initialize(): " << SDL_GetError() << std::endl;
					return false;
			}

			if (SDL_RenderSetLogicalSize(renderer, RENDER_WIDTH, RENDER_HEIGHT) < 0)
			{
					std::cout << "SDL_RenderSetLogicalSize() failed during initialize(): " << SDL_GetError() << std::endl;
					return false;
			}

			texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, RENDER_WIDTH, RENDER_HEIGHT);
			if (texture == nullptr)
			{
					std::cout << "SDL_CreateTexture() failed during initialize(): " << SDL_GetError() << std::endl;
					return false;
			}

			if (Configuration::getScanlinesEnabled())
			{
					scanlineTexture = generateScanlineTexture(renderer);
			}

			// Set up custom palette, if configured
			//
			if (!Configuration::getPaletteFileName().empty())
			{
					const uint32_t* palette = loadPalette(Configuration::getPaletteFileName());
					if (palette)
					{
							paletteRGB = palette;
					}
			}

			if (Configuration::getAudioEnabled())
			{
					// Initialize audio
					SDL_AudioSpec desiredSpec;
					desiredSpec.freq = Configuration::getAudioFrequency();
					desiredSpec.format = AUDIO_S8;
					desiredSpec.channels = 1;
					desiredSpec.samples = 2048;
					desiredSpec.callback = audioCallback;
					desiredSpec.userdata = NULL;

					SDL_AudioSpec obtainedSpec;
					SDL_OpenAudio(&desiredSpec, &obtainedSpec);

					// Start playing audio
					SDL_PauseAudio(0);
			}
		}

    return true;
}

/**
 * Shutdown libraries for exit.
 */
static void shutdown()
{
    SDL_CloseAudio();

    SDL_DestroyTexture(scanlineTexture);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);

    SDL_Quit();
}

uint8_t keys[6] = {0};


static void mainLoop(bool video, bool trace)
{
    SMBEngine engine(romImage);
    smbEngine = &engine;
    engine.reset();

    bool running = true;
    int progStartTime = 0;
    if(video) { progStartTime = SDL_GetTicks(); }
    int frame = 0;
    int sleep = 100;
    int enter = 0;

    uint64_t last_world_pos = 0xffffffff;
    uint64_t idle = 0;
    bool hammertime = false;

    // IJON: Expose the level to the fuzzer (reward unique levels)
    IJON_SET(level);

    while (running || video)
    {
        if(sleep == 0){
            if(enter==0){
                enter = 1;
                engine.writeData(0x0760, level);
            } else {
                uint8_t ch;
                if(read(STDIN_FILENO, &ch, 1) <1 ){
                    running = false;
                    if(!video){
                        break;
                    }
                }else{
                    sleep = ch;
                    keys[0] = !keys[0];
                }
            }
        } else {
            sleep --;
        }

        Controller& controller1 = engine.getController1();

        if(running){
            controller1.setButtonState(BUTTON_A,      keys[0] && hammertime);
            controller1.setButtonState(BUTTON_B,      enter && sleep && 1);
            controller1.setButtonState(BUTTON_RIGHT,  enter && sleep && 1);
            controller1.setButtonState(BUTTON_START,  enter);

            // IJON: Expose button state patterns
            IJON_SET(keys[0]);
            IJON_SET(enter);
            IJON_SET(sleep);

            engine.update();
        }

        uint64_t screen  = (uint64_t)engine.readData(0x6d);
        uint64_t pos     = (uint64_t)engine.readData(0x86);
        uint64_t world_pos = screen*255 + pos;

        uint64_t pos_y = ((uint64_t)engine.readData(0x00CE))*((uint64_t)engine.readData(0x00B5));

        // IJON: Expose Mario's progress horizontally and vertically
        IJON_MAX(world_pos); // reward maximizing horizontal progress
        IJON_MIN(pos_y);     // reward minimizing vertical position (falling is bad)

        // IJON: Expose unique world positions
        IJON_SET(world_pos);

        // IJON: Expose idleness (encourage minimizing idle)
        IJON_MIN(idle);

        if(trace && frame%4 == 0){
            printf("%d,%d\n", world_pos, pos_y);
        }

        if(engine.readData(0x07A0) > 0){ //skip pre level timer
            engine.writeData(0x07a0, 0);
        }
        if(engine.readData(0x0e) == 0x0b){
            IJON_CTX(0xdead); // context: Mario died
            return;
        }
        if(engine.readData(0xb5) > 0x01){
            IJON_CTX(0xbeef); // context: Mario fell below screen
            return;
        }
        if(world_pos > 44 && !hammertime){
            hammertime = true;
            IJON_CTX(0x1337); // context: Mario can now jump
        }
        if(world_pos == last_world_pos){
            idle += 1;
        }else{
            idle = 0;
            last_world_pos = world_pos;
        }
        if(hammertime && idle > 4){
            IJON_CTX(0x4444); // context: Mario is stuck
            return;
        }
        IJON_CMP(engine.readData(0x1d), 0x03); // Expose solid surface assertion

        frame++;
    }
}

int main(int argc, char** argv)
{
		bool video = false;
		bool trace = false;
		if(argc > 3){
			printf("usage: smbc level {trace|video}? < input\n");
			exit(0);
		}
		if(argc > 2 && strcmp(argv[2],"video")==0){
			video = true;
		}
		if(argc > 2 && strcmp(argv[2],"trace")==0){
			trace = true;
		}

		printf("got argc %d\n", argc);
		assert(argc > 1);

		level = atoi(argv[1]);
		printf("run level %d\n", level);

		if(level >= 36 || level < 0){
			printf("ERROR: invalid level...\n");
			printf("===== Levels: =====\n");
			printf("0:      Level 1-1\n");
			printf("1:  Pre Level 1-2\n");
			printf("2:      Level 1-2\n");
			printf("3:      Level 1-3\n");
			printf("4:      Level 1-4\n");
			printf("5:      Level 2-1\n");
			printf("6:  Pre Level 2-2\n");
			printf("7:      Level 2-2\n");
			printf("8:      Level 2-3\n");
			printf("9:      Level 2-4\n");
			printf("10:     Level 3-1\n");
			printf("11:     Level 3-2\n");
			printf("12:     Level 3-3\n");
			printf("13:     Level 3-4\n");
			printf("14:     Level 4-1\n");
			printf("15: Pre Level 4-2\n");
			printf("16:     Level 4-2\n");
			printf("17:     Level 4-3\n");
			printf("18:     Level 4-4\n");
			printf("19:     Level 5-1\n");
			printf("20:     Level 5-2\n");
			printf("21:     Level 5-3\n");
			printf("22:     Level 5-4\n");
			printf("23:     Level 6-1\n");
			printf("24:     Level 6-2\n");
			printf("25:     Level 6-3\n");
			printf("26:     Level 6-4\n");
			printf("27:     Level 7-1\n");
			printf("28: Pre Level 7-2\n");
			printf("29:     Level 7-2\n");
			printf("30:     Level 7-3\n");
			printf("31:     Level 7-4\n");
			printf("32:     Level 8-1\n");
			printf("33:     Level 8-2\n");
			printf("34:     Level 8-3\n");
			printf("35:     Level 8-4\n");
			exit(0);
		}

		

    if (!initialize(video))
    {
        std::cout << "Failed to initialize. Please check previous error messages for more information. The program will now exit.\n";
        return -1;
    }


		printf("running mainLoop\n");
    mainLoop(video, trace);
		printf("done mainLoop\n");
		if(video)	{
			shutdown();
		}

    return 0;
}
