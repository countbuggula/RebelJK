#pragma once

#include "qcommon/q_shared.h"

#ifdef __cplusplus
extern "C" {
#endif

void		Mission_Init( void );
qboolean	Mission_IsActive( void );
qboolean	Mission_QueueStartupCommands( void );
int			Mission_GetManifestText( char *buf, int bufSize );
qboolean	Mission_WriteResult( const char *jsonText, qboolean triggerQuit );
void		Mission_Shutdown( void );

#ifdef __cplusplus
}
#endif
