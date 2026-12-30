#include "../shared/sdl/sdl_input.cpp"

#include <cassert>
#include <cstdio>

clientStatic_t cls;
static int mouseEvents;
static int lastDx, lastDy;
static int totalDx, totalDy;

void QDECL Com_Printf( const char *, ... ) {}
void QDECL Com_DPrintf( const char *, ... ) {}
void Sys_QueEvent( int, sysEventType_t type, int dx, int dy, int, void * )
{
	assert( type == SE_MOUSE );
	++mouseEvents;
	lastDx = dx;
	lastDy = dy;
	totalDx += dx;
	totalDy += dy;
}

static void Motion( int x, int y )
{
	SDL_MouseMotionEvent motion = {};
	motion.x = x;
	motion.y = y;
	IN_NoWarpMotion( motion, 1 );
}

static void PumpMotion()
{
	for ( int i = 0; i < 3; ++i ) {
		SDL_Delay( 5 );
		SDL_PumpEvents();
		SDL_Event event;
		while ( SDL_PeepEvents( &event, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEMOTION ) > 0 ) {
			IN_NoWarpMotion( event.motion, 1 );
		}
	}
}

int main()
{
	assert( SDL_Init( SDL_INIT_VIDEO ) == 0 );
	SDL_window = SDL_CreateWindow( "Mouse lock test", SDL_WINDOWPOS_UNDEFINED,
		SDL_WINDOWPOS_UNDEFINED, 320, 240, SDL_WINDOW_SHOWN );
	assert( SDL_window );
	assert( SDL_SetWindowInputFocus( SDL_window ) == 0 );
	SDL_PumpEvents();

	cvar_t noGrab = {};
	in_nograb = &noGrab;
	mouseAvailable = qtrue;
	mouseMode = MOUSE_MODE_NOWARP;
	cls.state = CA_ACTIVE;
	IN_ActivateMouse();
	IN_ActivateMouse();
	assert( mouseActive && SDL_GetWindowGrab( SDL_window ) );

	Motion( 160, 120 );
	Motion( 290, 120 );
	assert( mouseEvents == 1 && lastDx == 130 && lastDy == 0 );
	assert( noWarpRecenterPending && lastNoWarpX == 160 && lastNoWarpY == 120 );
	Motion( 160, 120 );
	assert( mouseEvents == 1 );
	Motion( 170, 120 );
	assert( mouseEvents == 2 && lastDx == 10 );
	Motion( 290, 120 );
	assert( mouseEvents == 3 && noWarpRecenterPending );
	Motion( 288, 120 );
	assert( mouseEvents == 3 );
	Motion( 290, 120 );
	assert( mouseEvents == 4 && lastDx == 2 && noWarpRecenterPending );
	Motion( 160, 120 );
	assert( mouseEvents == 4 && !noWarpRecenterPending );
	Motion( 288, 120 );
	assert( mouseEvents == 4 );
	Motion( 290, 120 );
	assert( mouseEvents == 5 && lastDx == 2 && noWarpRecenterPending );

	SDL_WarpMouseInWindow( SDL_window, -100, 120 );
	SDL_Delay( 10 );
	SDL_PumpEvents();
	int x, y;
	SDL_GetMouseState( &x, &y );
	assert( x >= 0 && x < 320 && y >= 0 && y < 240 );
	SDL_FlushEvent( SDL_MOUSEMOTION );
	SDL_WarpMouseInWindow( SDL_window, 160, 120 );
	SDL_Delay( 10 );
	SDL_PumpEvents();
	SDL_FlushEvent( SDL_MOUSEMOTION );
	hasNoWarpPos = qfalse;
	noWarpRecenterPending = qfalse;
	noWarpSuppressJump = qfalse;
	Motion( 160, 120 );
	int initialDx = totalDx;
	for ( int i = 0; i < 10; ++i ) {
		for ( int step = 1; step <= 3; ++step ) {
			SDL_WarpMouseInWindow( SDL_window, 160 + step * 40, 120 );
			PumpMotion();
		}
	}
	if ( totalDx - initialDx != 1200 )
		std::fprintf( stderr, "expected 1200 units of movement, got %d\n", totalDx - initialDx );
	assert( totalDx - initialDx == 1200 );

	int initialDy = totalDy;
	for ( int i = 0; i < 10; ++i ) {
		for ( int step = 1; step <= 3; ++step ) {
			SDL_WarpMouseInWindow( SDL_window, 160, 120 - step * 32 );
			PumpMotion();
		}
	}
	assert( totalDy - initialDy == -960 );

	noGrab.integer = 1;
	noGrab.modified = qtrue;
	IN_ActivateMouse();
	assert( !SDL_GetWindowGrab( SDL_window ) );
	assert( !noWarpRecenterPending && !hasNoWarpPos );
	Motion( 160, 120 );
	Motion( 290, 120 );
	assert( !noWarpRecenterPending && lastNoWarpX == 290 );

	noGrab.integer = 0;
	noGrab.modified = qtrue;
	IN_ActivateMouse();
	assert( SDL_GetWindowGrab( SDL_window ) );
	Motion( 290, 120 );
	assert( noWarpRecenterPending && lastNoWarpX == 160 );
	IN_DeactivateMouse( qtrue, qfalse );
	assert( !mouseActive && !SDL_GetWindowGrab( SDL_window ) );
	mouseMode = MOUSE_MODE_WARP;
	IN_ActivateMouse();
	assert( mouseActive && SDL_GetWindowGrab( SDL_window ) && SDL_GetRelativeMouseMode() );
	IN_DeactivateMouse( qtrue, qfalse );
	assert( !mouseActive && !SDL_GetWindowGrab( SDL_window ) && !SDL_GetRelativeMouseMode() );

	SDL_DestroyWindow( SDL_window );
	SDL_Quit();
	std::puts( "PASS: SDL mouse lock" );
	return 0;
}
