#include "MenuMode.h"
#include "../Utility/Utils.h"
#include <iostream>
#include "../SDL.h"
#include "../Utility/Utils.h"

/// -------------- DEFINES --------------
#define MIN(a,b) (((a)<(b))?(a):(b))
#define MAX(a,b) (((a)>(b))?(a):(b))

//#define MENU_DEBUG
#define MENU_ERROR

#ifdef MENU_DEBUG
#define MENU_DEBUG_PRINTF(...)   printf(__VA_ARGS__);
#else
#define MENU_DEBUG_PRINTF(...)
#endif //MENU_DEBUG

#ifdef MENU_ERROR
#define MENU_ERROR_PRINTF(...)   printf(__VA_ARGS__);
#else
#define MENU_ERROR_PRINTF(...)
#endif //MENU_ERROR

#define SCREEN_HORIZONTAL_SIZE      240 //RES_HW_SCREEN_HORIZONTAL
#define SCREEN_VERTICAL_SIZE        240 //RES_HW_SCREEN_VERTICAL

#define FPS_MENU                    60

/* Advanced-style compact text list */
#define MENU_ITEM_HEIGHT            14      /* row height (pixels) */
#define MENU_ITEM_START_Y           40      /* first row Y */

#define MENU_FONT_NAME_TITLE        "/usr/games/menu_resources/picoarch.ttf"
#define MENU_FONT_SIZE_TITLE        8      /* main item font */
#define MENU_FONT_NAME_INFO         "/usr/games/menu_resources/picoarch.ttf"
#define MENU_FONT_SIZE_INFO         8      /* secondary font */
#define MENU_FONT_NAME_SMALL_INFO   "/usr/games/menu_resources/picoarch.ttf"
#define MENU_FONT_SIZE_SMALL_INFO   8       /* small font */

#define MENU_TEXT_COLOR_R           255
#define MENU_TEXT_COLOR_G           255
#define MENU_TEXT_COLOR_B           255
#define MENU_SEL_COLOR_R            18
#define MENU_SEL_COLOR_G            226
#define MENU_SEL_COLOR_B            96       /* yellow-tinted white for selection */

#define MENU_OVERLAY_ALPHA          204       /* dim level (0-255) */

/* progress bar helpers (retained for potential future use) */
#define WHITE_MAIN_R                236
#define WHITE_MAIN_G                236
#define WHITE_MAIN_B                236
#define GRAY_MAIN_R                 85
#define GRAY_MAIN_G                 85
#define GRAY_MAIN_B                 85

#define MAX_SAVE_SLOTS              9

#define MAXPATHLEN                  512


/// -------------- STATIC VARIABLES --------------
SDL_Surface * MenuMode::backup_hw_screen = NULL;
SDL_Surface * MenuMode::draw_screen = NULL;
int MenuMode::backup_key_repeat_delay=0;
int MenuMode::backup_key_repeat_interval=0;
TTF_Font *MenuMode::menu_title_font = NULL;
TTF_Font *MenuMode::menu_info_font = NULL;
TTF_Font *MenuMode::menu_small_info_font = NULL;
int *MenuMode::idx_menus = NULL;
int MenuMode::nb_menu_zones = 0;
int MenuMode::menuItem=0;
int MenuMode::stop_menu_loop = 0;

SDL_Color MenuMode::text_color = {MENU_TEXT_COLOR_R, MENU_TEXT_COLOR_G, MENU_TEXT_COLOR_B};
SDL_Color MenuMode::highlight_color = {MENU_SEL_COLOR_R, MENU_SEL_COLOR_G, MENU_SEL_COLOR_B};
static SDL_Color disabled_color = {102, 102, 102};

int MenuMode::volume_percentage = 0;
int MenuMode::brightness_percentage = 0;
int MenuMode::led_brightness = 0;
int MenuMode::led_mode = 0;

#undef X
#define X(a, b) b,
const char *MenuMode::aspect_ratio_name[] = {ASPECT_RATIOS};
int MenuMode::aspect_ratio = ASPECT_RATIOS_TYPE_STRECHED;
int MenuMode::aspect_ratio_factor_percent = 50;
int MenuMode::aspect_ratio_factor_step = 10;

Configuration *MenuMode::config = NULL;
int MenuMode::savestate_slot = 0;
int MenuMode::indexChooseLayout = 0;

/// USB stuff
int usb_data_connected = 0;
int usb_sharing = 0;


/// -------------- FUNCTIONS IMPLEMENTATION --------------
void MenuMode::init(Configuration &c)
{
	MENU_DEBUG_PRINTF("Init MenuMode\n");
	/// ----- Loading the fonts -----
	menu_title_font = TTF_OpenFont(MENU_FONT_NAME_TITLE, MENU_FONT_SIZE_TITLE);
	if(!menu_title_font){
		MENU_ERROR_PRINTF("ERROR in init_menu_SDL: Could not open menu font %s, %s\n", MENU_FONT_NAME_TITLE, SDL_GetError());
	}
	menu_info_font = TTF_OpenFont(MENU_FONT_NAME_INFO, MENU_FONT_SIZE_INFO);
	if(!menu_info_font){
		MENU_ERROR_PRINTF("ERROR in init_menu_SDL: Could not open menu font %s, %s\n", MENU_FONT_NAME_INFO, SDL_GetError());
	}
	menu_small_info_font = TTF_OpenFont(MENU_FONT_NAME_SMALL_INFO, MENU_FONT_SIZE_SMALL_INFO);
	if(!menu_small_info_font){
		MENU_ERROR_PRINTF("ERROR in init_menu_SDL: Could not open menu font %s, %s\n", MENU_FONT_NAME_SMALL_INFO, SDL_GetError());
	}

	/// ----- Copy virtual_hw_screen at init ------
	SDL_Surface * virtual_hw_screen = SDL::getWindow();
	backup_hw_screen = SDL_CreateRGBSurface(SDL_SWSURFACE,
			virtual_hw_screen->w, virtual_hw_screen->h, 32, 0, 0, 0, 0);
	if(backup_hw_screen == NULL){
		MENU_ERROR_PRINTF("ERROR in init_menu_SDL: Could not create backup_hw_screen: %s\n", SDL_GetError());
	}

	/// ------ Save config pointer ------
	config = &c;

	/// ------ Init menu zones ------
	init_menu_zones();

	return;
}


void MenuMode::end( )
{
	MENU_DEBUG_PRINTF("End MenuMode \n");
	/// ------ Close font -------
	TTF_CloseFont(menu_title_font);
	TTF_CloseFont(menu_info_font);
	TTF_CloseFont(menu_small_info_font);

	/// ------ Free Surfaces -------
	if(backup_hw_screen != NULL){
		SDL_FreeSurface(backup_hw_screen);
	}

	/// ------ Free Menu memory and reset vars -----
	if(idx_menus){
		free(idx_menus);
	}
	idx_menus=NULL;
	nb_menu_zones = 0;

	return;
}

void MenuMode::stop( ){
	stop_menu_loop = 1;
}
/****************************/
/*    Quick Resume Menu     */
/****************************/
int MenuMode::launchResumeMenu( )
{
	MENU_DEBUG_PRINTF("Launch Quick Resume Menu\n");

	SDL_Surface *virtual_hw_screen = SDL::getWindow();
	SDL_Event event;
	uint32_t prev_ms = SDL_GetTicks();
	uint32_t cur_ms;
	uint8_t screen_refresh = 1;
	int choice = RESUME_GAME_CHOICE;
	static const char *options[] = {"RESUME GAME", "NEW GAME"};
	const int nb_options = 2;

	/// Save prev key repeat params and set new Key repeat
	SDL_GetKeyRepeat(&backup_key_repeat_delay, &backup_key_repeat_interval);
	if(SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL)){
		MENU_ERROR_PRINTF("ERROR with SDL_EnableKeyRepeat: %s\n", SDL_GetError());
	}

	/// ------ Copy currently displayed screen -------
	SDL_Surface *bg = SDL_CreateRGBSurface(SDL_SWSURFACE,
			virtual_hw_screen->w, virtual_hw_screen->h, 32, 0, 0, 0, 0);
	if(bg){
		SDL_BlitSurface(virtual_hw_screen, NULL, bg, NULL);
	}

	/// ------ Main loop ---------
	while (1)
	{
		/// -------- Handle Keyboard Events ---------
		while (SDL_PollEvent(&event))
			switch(event.type)
			{
			case SDL_QUIT:
				SDL_FreeSurface(bg);
				return RESUME_CANCELLED;

			case SDL_KEYDOWN:
				switch (event.key.keysym.sym)
				{
				case SDLK_b:
				case SDLK_q:
				case SDLK_ESCAPE:
					SDL_FreeSurface(bg);
					return RESUME_CANCELLED;

				case SDLK_u:
				case SDLK_UP:
					MENU_DEBUG_PRINTF("UP\n");
					choice = (choice == 0) ? (nb_options - 1) : 0;
					screen_refresh = 1;
					break;

				case SDLK_d:
				case SDLK_DOWN:
					MENU_DEBUG_PRINTF("DOWN\n");
					choice = (choice == 0) ? 1 : 0;
					screen_refresh = 1;
					break;

				case SDLK_a:
				case SDLK_RETURN:
					MENU_DEBUG_PRINTF("Resume choice: %d (%s)\n", choice, options[choice]);
					SDL_FreeSurface(bg);
					return choice;

				default:
					break;
				}
				break;
			}

		/// --------- Handle FPS ---------
		cur_ms = SDL_GetTicks();
		if(cur_ms-prev_ms < 1000/FPS_MENU){
			SDL_Delay(1000/FPS_MENU - (cur_ms-prev_ms));
		}
		prev_ms = SDL_GetTicks();

		/// --------- Refresh screen ---------
		if(screen_refresh){
			/* Blit backup (game list screenshot) and dim it */
			if(bg){
				SDL_BlitSurface(bg, NULL, virtual_hw_screen, NULL);
			}

			/* Dim overlay */
			{
				SDL_Surface *dim = SDL_CreateRGBSurface(SDL_SWSURFACE,
					SCREEN_HORIZONTAL_SIZE, SCREEN_VERTICAL_SIZE, 32, 0, 0, 0, 0);
				if(dim){
					SDL_FillRect(dim, NULL, SDL_MapRGB(dim->format, 0, 0, 0));
					SDL_SetAlpha(dim, SDL_SRCALPHA, MENU_OVERLAY_ALPHA);
					SDL_BlitSurface(dim, NULL, virtual_hw_screen, NULL);
					SDL_FreeSurface(dim);
				}
			}

			/* Draw the two options using the same RetroFE menu style */
			int total_height = nb_options * MENU_ITEM_HEIGHT;
			int start_y = (SCREEN_VERTICAL_SIZE - total_height) / 2;
			if(start_y < MENU_ITEM_START_Y) start_y = MENU_ITEM_START_Y;

			for(int i = 0; i < nb_options; i++){
				int y = start_y + i * MENU_ITEM_HEIGHT + MENU_ITEM_HEIGHT / 2;
				bool selected = (i == choice);

				/* Selector ">" */
				SDL_Surface *sel = TTF_RenderText_Blended(menu_title_font,
					selected ? ">" : " ", highlight_color);
				if(sel){
					SDL_Rect pos = {6, (Sint16)(y - sel->h / 2)};
					SDL_BlitSurface(sel, NULL, virtual_hw_screen, &pos);
					SDL_FreeSurface(sel);
				}

				/* Label */
				SDL_Color col = selected ? highlight_color : text_color;
				SDL_Surface *txt = TTF_RenderText_Blended(menu_title_font,
					options[i], col);
				if(txt){
					SDL_Rect pos = {20, (Sint16)(y - txt->h / 2)};
					SDL_BlitSurface(txt, NULL, virtual_hw_screen, &pos);
					SDL_FreeSurface(txt);
				}
			}

			SDL::renderAndFlipWindow();
			screen_refresh = 0;
		}
	}
}





void MenuMode::add_menu_zone(ENUM_MENU_TYPE menu_type){
	/// ------ Increase nb of menu zones -------
	nb_menu_zones++;

	/// ------ Realloc idx Menus array -------
	if(!idx_menus){
		idx_menus = (int*) malloc(nb_menu_zones*sizeof(int));
	}
	else{
		int *temp = (int*) realloc(idx_menus, nb_menu_zones*sizeof(int));
		idx_menus = temp;
	}
	idx_menus[nb_menu_zones-1] = menu_type;
}

void MenuMode::init_menu_zones(){
	/// Init Volume Menu
	add_menu_zone(MENU_TYPE_VOLUME);
	/// Init Brightness Menu
	add_menu_zone(MENU_TYPE_BRIGHTNESS);
	/// Init LED Brightness Menu
	add_menu_zone(MENU_TYPE_LED_BRIGHTNESS);
	/// Init LED Mode Menu
	add_menu_zone(MENU_TYPE_LED_MODE);
	/// Init Save Menu
	//add_menu_zone(MENU_TYPE_SAVE);
	/// Init Load Menu
	//add_menu_zone(MENU_TYPE_LOAD);
	/// Init Aspect Ratio Menu
	//add_menu_zone(MENU_TYPE_ASPECT_RATIO);
	/// Init Exit Menu
	//add_menu_zone(MENU_TYPE_EXIT);
	/// Init USB Menu
	add_menu_zone(MENU_TYPE_USB);
	/// Init Theme Menu
	add_menu_zone(MENU_TYPE_THEME);
	/// Init Powerdown Menu
	add_menu_zone(MENU_TYPE_POWERDOWN);
}


void MenuMode::init_menu_system_values(){
	FILE *fp;
	char res[100];

	/// ------- Get system volume percentage --------
	fp = popen(SHELL_CMD_VOLUME_GET, "r");
	if (fp == NULL) {
		MENU_ERROR_PRINTF("Failed to run command %s\n", SHELL_CMD_VOLUME_GET );
		volume_percentage = 50; ///wrong value: setting default to 50
	}
	else{
		fgets(res, sizeof(res)-1, fp);
		pclose(fp);

		/// Check if Volume is a number (at least the first char)
		if(res[0] < '0' || res[0] > '9'){
			MENU_ERROR_PRINTF("Wrong return value: %s for volume cmd: %s\n",res, SHELL_CMD_VOLUME_GET);
			volume_percentage = 50; ///wrong value: setting default to 50
		}
		else{
			volume_percentage = atoi(res);
			MENU_DEBUG_PRINTF("System volume = %d%%\n", volume_percentage);
		}
	}

	/// ------- Get system brightness percentage -------
	fp = popen(SHELL_CMD_BRIGHTNESS_GET, "r");
	if (fp == NULL) {
		MENU_ERROR_PRINTF("Failed to run command %s\n", SHELL_CMD_BRIGHTNESS_GET );
		brightness_percentage = 50; ///wrong value: setting default to 50
	}
	else{
		fgets(res, sizeof(res)-1, fp);
		pclose(fp);

		/// Check if brightness is a number (at least the first char)
		if(res[0] < '0' || res[0] > '9'){
			MENU_ERROR_PRINTF("Wrong return value: %s for volume cmd: %s\n",res, SHELL_CMD_BRIGHTNESS_GET);
			brightness_percentage = 50; ///wrong value: setting default to 50
		}
		else{
			brightness_percentage = atoi(res);
			MENU_DEBUG_PRINTF("System brightness = %d%%\n", brightness_percentage);
		}
	}

	/// ------- Get USB Value -------
	usb_data_connected = Utils::executeRawPath(SHELL_CMD_SHARE_IS_USB_DATA_CONNECTED);
	usb_sharing = Utils::executeRawPath(SHELL_CMD_SHARE_IS_SHARING);

	/// ------- Get LED brightness -------
	fp = popen(SHELL_CMD_LED_GET, "r");
	if (fp == NULL) {
		MENU_ERROR_PRINTF("Failed to run command %s\n", SHELL_CMD_LED_GET );
		led_brightness = 0;
	}
	else{
		res[0] = '\0';
		fgets(res, sizeof(res)-1, fp);
		pclose(fp);
		if(res[0] < '0' || res[0] > '9'){
			led_brightness = 0;
		}
		else{
			led_brightness = atoi(res);
		}
	}

	/// ------- Get LED mode -------
	fp = popen(SHELL_CMD_LED_MODE_GET, "r");
	if (fp == NULL) {
		MENU_ERROR_PRINTF("Failed to run command %s\n", SHELL_CMD_LED_MODE_GET );
		led_mode = 0;
	}
	else{
		res[0] = '\0';
		fgets(res, sizeof(res)-1, fp);
		pclose(fp);
		if(res[0] < '0' || res[0] > '9'){
			led_mode = 0;
		}
		else{
			led_mode = atoi(res);
		}
	}

	/** Sanity check if usb not connected */
	if(!usb_data_connected){
		usb_sharing = 0;

		if(idx_menus[menuItem] == MENU_TYPE_USB){
			menuItem = 0;
		}
	}

	/** Sanity check if currently in USB sharing (should not happen) */
	if(usb_sharing){

		/// Force USB menu to launch
		for(int cur_idx=0; cur_idx < nb_menu_zones; cur_idx++){
			if(idx_menus[cur_idx] == MENU_TYPE_USB){
				menuItem = cur_idx;
				printf("USB mounted, setting menu item to %d\n", menuItem);
				break;
			}
		}
	}
}

void MenuMode::draw_menu_item(SDL_Surface *surface, int idx, int y, bool selected, uint8_t menu_confirmation, uint8_t menu_action){
	SDL_Surface *text_surface = NULL;
	SDL_Rect text_pos;
	char text_tmp[100];
	SDL_Color color = selected ? highlight_color : text_color;
	char *curLayoutName;

	/* Selector ">" for the active item */
	text_surface = TTF_RenderText_Blended(menu_title_font, selected ? ">" : " ", highlight_color);
	if(text_surface){
		text_pos.x = 6;
		text_pos.y = y - text_surface->h/2;
		SDL_BlitSurface(text_surface, NULL, surface, &text_pos);
		SDL_FreeSurface(text_surface);
	}

	switch(idx_menus[idx]){
	case MENU_TYPE_VOLUME:
		sprintf(text_tmp, "VOLUME         %d%%", volume_percentage);
		break;
	case MENU_TYPE_BRIGHTNESS:
		sprintf(text_tmp, "BRIGHTNESS     %d%%", brightness_percentage);
		break;

	case MENU_TYPE_LED_BRIGHTNESS:
		{
			const char *led_names[] = {"OFF", "LOW", "MED", "HIGH"};
			sprintf(text_tmp, "LED Brightness  %s", led_names[led_brightness]);
		}
		break;
	case MENU_TYPE_LED_MODE:
		{
			const char *mode_names[] = {"CONSTANT", "BREATHING"};
			sprintf(text_tmp, "LED Mode        %s", mode_names[led_mode]);
		}
		break;



	case MENU_TYPE_USB:
		if(menu_confirmation && selected){
			sprintf(text_tmp, "USB  %s?", usb_sharing ? "EJECT" : "MOUNT");
		}
		else{
			if(!usb_data_connected){
				color = disabled_color;
			}
			sprintf(text_tmp, "USB  %s", usb_sharing ? "EJECT" : "MOUNT");
		}
		break;
	case MENU_TYPE_THEME:
		curLayoutName = (char*)Utils::getFileName( (config->layouts_.at(indexChooseLayout)).first ).c_str();
		if(menu_confirmation && selected){
			sprintf(text_tmp, "SET  %s?", curLayoutName);
		}
		else{
			sprintf(text_tmp, "THEME  %s", curLayoutName);
		}
		break;

	case MENU_TYPE_POWERDOWN:
		sprintf(text_tmp, "%s", (menu_confirmation && selected) ? "POWER OFF?" : "POWERDOWN");
		break;
	default:
		text_tmp[0] = '\0';
		break;
	}

	if(text_tmp[0]){
		text_surface = TTF_RenderText_Blended(menu_title_font, text_tmp, color);
		if(text_surface){
			text_pos.x = 20;
			text_pos.y = y - text_surface->h/2;
			SDL_BlitSurface(text_surface, NULL, surface, &text_pos);
			SDL_FreeSurface(text_surface);
		}
	}
}

void MenuMode::menu_screen_refresh(int menuItem, int prevItem, int scroll, uint8_t menu_confirmation, uint8_t menu_action){
	(void)prevItem;
	(void)scroll;

	SDL_Surface * virtual_hw_screen = SDL::getWindow();

	/* Blit backup (game screenshot) as background and dim it */
	if(SDL_BlitSurface(backup_hw_screen, NULL, virtual_hw_screen, NULL)){
		MENU_ERROR_PRINTF("ERROR Could not blit backup: %s\n", SDL_GetError());
	}

	/* Dim overlay: create a full-size black surface with per-surface alpha */
	{
		SDL_Surface *dim = SDL_CreateRGBSurface(SDL_SWSURFACE,
			SCREEN_HORIZONTAL_SIZE, SCREEN_VERTICAL_SIZE, 32, 0, 0, 0, 0);
		if(dim){
			SDL_FillRect(dim, NULL, SDL_MapRGB(dim->format, 0, 0, 0));
			SDL_SetAlpha(dim, SDL_SRCALPHA, MENU_OVERLAY_ALPHA);
			SDL_BlitSurface(dim, NULL, virtual_hw_screen, NULL);
			SDL_FreeSurface(dim);
		}
	}

	/* Draw all items vertically, no background highlights */
	int total_height = nb_menu_zones * MENU_ITEM_HEIGHT;
	int start_y = (SCREEN_VERTICAL_SIZE - total_height) / 2;
	if(start_y < MENU_ITEM_START_Y) start_y = MENU_ITEM_START_Y;

	for(int i = 0; i < nb_menu_zones; i++){
		int y = start_y + i * MENU_ITEM_HEIGHT + MENU_ITEM_HEIGHT/2;
		bool selected = (i == menuItem);
		draw_menu_item(virtual_hw_screen, i, y, selected, menu_confirmation, menu_action);
	}

	/* Flip */
	SDL::renderAndFlipWindow();
}


int MenuMode::launch( )
{
	MENU_DEBUG_PRINTF("Launch MenuMode\n");

	SDL_Event event;
	uint32_t prev_ms = SDL_GetTicks();
	uint32_t cur_ms = SDL_GetTicks();
	uint8_t screen_refresh = 1;
	char shell_cmd[100];
	uint8_t menu_confirmation = 0;
	stop_menu_loop = 0;
	indexChooseLayout = config->currentLayoutIdx_;
	int returnCode = MENU_RETURN_OK;

	/// ------ Get System values -------
	init_menu_system_values();

	/// Save prev key repeat params and set new Key repeat
	SDL_GetKeyRepeat(&backup_key_repeat_delay, &backup_key_repeat_interval);
	if(SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL)){
		MENU_ERROR_PRINTF("ERROR with SDL_EnableKeyRepeat: %s\n", SDL_GetError());
	}

	/// ------ Copy currently displayed screen -------
	SDL_Surface * virtual_hw_screen = SDL::getWindow();
	if(SDL_BlitSurface(virtual_hw_screen, NULL, backup_hw_screen, NULL)){
		MENU_ERROR_PRINTF("ERROR Could not copy virtual_hw_screen: %s\n", SDL_GetError());
	}

	/// -------- Main loop ---------
	while (!stop_menu_loop)
	{
		/// -------- Handle Keyboard Events ---------
		while (SDL_PollEvent(&event))
			switch(event.type)
			{
			case SDL_QUIT:
				stop_menu_loop = 1;
				returnCode = MENU_RETURN_EXIT;
				break;
			case SDL_KEYDOWN:
				switch (event.key.keysym.sym)
				{
				case SDLK_b:
					if(menu_confirmation){
						menu_confirmation = 0;
						screen_refresh = 1;
					}
					else{
						stop_menu_loop = 1;
					}
					break;

				case SDLK_q:
				case SDLK_ESCAPE:
					if(usb_sharing) break;
					stop_menu_loop = 1;
					break;

				case SDLK_d:
				case SDLK_DOWN:
					MENU_DEBUG_PRINTF("DOWN\n");
					if(usb_sharing) break;

					menuItem++;
					if (menuItem>=nb_menu_zones) menuItem=0;

					if(idx_menus[menuItem] == MENU_TYPE_USB && !usb_data_connected){
						menuItem++;
						if (menuItem>=nb_menu_zones) menuItem=0;
					}
					menu_confirmation = 0;
					screen_refresh = 1;
					break;

				case SDLK_u:
				case SDLK_UP:
					MENU_DEBUG_PRINTF("UP\n");
					if(usb_sharing) break;

					menuItem--;
					if (menuItem<0) menuItem=nb_menu_zones-1;

					if(idx_menus[menuItem] == MENU_TYPE_USB && !usb_data_connected){
						menuItem--;
						if (menuItem<0) menuItem=nb_menu_zones-1;
					}
					menu_confirmation = 0;
					screen_refresh = 1;
					break;

				case SDLK_l:
				case SDLK_LEFT:
					if(idx_menus[menuItem] == MENU_TYPE_VOLUME){
						MENU_DEBUG_PRINTF("Volume DOWN\n");
						volume_percentage = (volume_percentage < STEP_CHANGE_VOLUME)?
								0:(volume_percentage-STEP_CHANGE_VOLUME);
						sprintf(shell_cmd, "%s %d", SHELL_CMD_VOLUME_SET, volume_percentage);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_BRIGHTNESS){
						MENU_DEBUG_PRINTF("Brightness DOWN\n");
						brightness_percentage = (brightness_percentage < STEP_CHANGE_BRIGHTNESS)?
								0:(brightness_percentage-STEP_CHANGE_BRIGHTNESS);
						sprintf(shell_cmd, "%s %d", SHELL_CMD_BRIGHTNESS_SET, brightness_percentage);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_LED_BRIGHTNESS){
						MENU_DEBUG_PRINTF("LED Brightness DOWN\n");
						led_brightness = (led_brightness > 0)?(led_brightness-1):3;
						sprintf(shell_cmd, "%s %d", SHELL_CMD_LED_SET, led_brightness);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_LED_MODE){
						MENU_DEBUG_PRINTF("LED Mode DOWN\n");
						led_mode = (led_mode > 0)?(led_mode-1):1;
						sprintf(shell_cmd, "%s %d", SHELL_CMD_LED_MODE_SET, led_mode);
						system(shell_cmd);
						screen_refresh = 1;
					}

					else if(idx_menus[menuItem] == MENU_TYPE_THEME){
						MENU_DEBUG_PRINTF("Theme previous\n");
						indexChooseLayout = (!indexChooseLayout)?(config->layouts_.size()-1):(indexChooseLayout-1);
						screen_refresh = 1;
					}
					break;

				case SDLK_r:
				case SDLK_RIGHT:
					if(idx_menus[menuItem] == MENU_TYPE_VOLUME){
						MENU_DEBUG_PRINTF("Volume UP\n");
						volume_percentage = (volume_percentage > 100 - STEP_CHANGE_VOLUME)?
								100:(volume_percentage+STEP_CHANGE_VOLUME);
						sprintf(shell_cmd, "%s %d", SHELL_CMD_VOLUME_SET, volume_percentage);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_BRIGHTNESS){
						MENU_DEBUG_PRINTF("Brightness UP\n");
						brightness_percentage = (brightness_percentage > 100 - STEP_CHANGE_BRIGHTNESS)?
								100:(brightness_percentage+STEP_CHANGE_BRIGHTNESS);
						sprintf(shell_cmd, "%s %d", SHELL_CMD_BRIGHTNESS_SET, brightness_percentage);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_LED_BRIGHTNESS){
						MENU_DEBUG_PRINTF("LED Brightness UP\n");
						led_brightness = (led_brightness < 3)?(led_brightness+1):0;
						sprintf(shell_cmd, "%s %d", SHELL_CMD_LED_SET, led_brightness);
						system(shell_cmd);
						screen_refresh = 1;
					}
					else if(idx_menus[menuItem] == MENU_TYPE_LED_MODE){
						MENU_DEBUG_PRINTF("LED Mode UP\n");
						led_mode = (led_mode < 1)?(led_mode+1):0;
						sprintf(shell_cmd, "%s %d", SHELL_CMD_LED_MODE_SET, led_mode);
						system(shell_cmd);
						screen_refresh = 1;
					}

					else if(idx_menus[menuItem] == MENU_TYPE_THEME){
						MENU_DEBUG_PRINTF("Theme next\n");
						indexChooseLayout = (indexChooseLayout+1)%config->layouts_.size();
						screen_refresh = 1;
					}
					break;

				case SDLK_a:
				case SDLK_RETURN:
					if(idx_menus[menuItem] == MENU_TYPE_USB){
						MENU_DEBUG_PRINTF("USB %s\n", usb_sharing?"unmount":"mount");
						if(menu_confirmation){
							MENU_DEBUG_PRINTF("%s USB - confirmed\n", usb_sharing?"Unmount":"Mount");
							menu_screen_refresh(menuItem, 0, 0, menu_confirmation, 1);

							bool res = Utils::executeRawPath(usb_sharing?SHELL_CMD_SHARE_STOP:SHELL_CMD_SHARE_START);
							if (!res) {
								MENU_ERROR_PRINTF("Failed to run command\n");
							}
							else{
								usb_sharing = !usb_sharing;
							}
							menu_confirmation = 0;
							screen_refresh = 1;
						}
						else{
							MENU_DEBUG_PRINTF("%s USB - asking confirmation\n", usb_sharing?"Unmount":"Mount");
							menu_confirmation = 1;
							screen_refresh = 1;
						}
					}
					else if(idx_menus[menuItem] == MENU_TYPE_THEME){
						if(menu_confirmation){
							MENU_DEBUG_PRINTF("Theme change - confirmed\n");
							menu_screen_refresh(menuItem, 0, 0, menu_confirmation, 1);
							config->exportCurrentLayout(Utils::combinePath(Configuration::absolutePath, "layout.conf"),
									Utils::getFileName( (config->layouts_.at(indexChooseLayout)).first ));
							stop_menu_loop = 1;
							returnCode = MENU_RETURN_EXIT;
						}
						else{
							MENU_DEBUG_PRINTF("Theme change - asking confirmation\n");
							menu_confirmation = 1;
							screen_refresh = 1;
						}
					}
					else if(idx_menus[menuItem] == MENU_TYPE_POWERDOWN){
						if(menu_confirmation){
							MENU_DEBUG_PRINTF("Powerdown - confirmed\n");
							menu_screen_refresh(menuItem, 0, 0, menu_confirmation, 1);
							sprintf(shell_cmd, "%s", SHELL_CMD_POWERDOWN);
							system(shell_cmd);
							return MENU_RETURN_EXIT;
						}
						else{
							MENU_DEBUG_PRINTF("Powerdown - asking confirmation\n");
							menu_confirmation = 1;
							screen_refresh = 1;
						}
					}
					break;

				default:
					break;
				}
				break;
			}

		/// --------- Handle FPS ---------
		cur_ms = SDL_GetTicks();
		if(cur_ms-prev_ms < 1000/FPS_MENU){
			SDL_Delay(1000/FPS_MENU - (cur_ms-prev_ms));
		}
		prev_ms = SDL_GetTicks();

		/// --------- Refresh screen
		if(screen_refresh){
			menu_screen_refresh(menuItem, 0, 0, menu_confirmation, 0);
		}
		screen_refresh = 0;
	}

	/// ------ Reset prev key repeat params -------
	if(SDL_EnableKeyRepeat(backup_key_repeat_delay, backup_key_repeat_interval)){
		MENU_ERROR_PRINTF("ERROR with SDL_EnableKeyRepeat: %s\n", SDL_GetError());
	}
	return returnCode;
}