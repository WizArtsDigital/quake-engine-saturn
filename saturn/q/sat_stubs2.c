/*
Quake Engine - Sega Saturn port
sat_stubs2.c: empty stand-ins for functions of the parts this build
leaves out. None of them is reached when the engine runs without a
local player (the only mode this build has so far).

New file, written for this port. GPL v2 or later.
*/
void CL_Disconnect () {}
void CL_Disconnect_f () {}
void CL_NextDemo () {}
void CL_StopPlayback () {}
void CL_SendCmd () {}
void CL_EstablishConnection () {}
int  CL_ReadFromServer () { return 0; }
void CL_Init () {}
void CL_DecayLights () {}
void S_Update () {}
void S_Init () {}
void S_Shutdown () {}
void SCR_BeginLoadingPlaque () {}
void SCR_EndLoadingPlaque () {}
void SCR_UpdateScreen () {}
void SCR_Init () {}
void V_Init () {}
void VID_Init () {}
void VID_Shutdown () {}
void Sbar_Init () {}
void R_InitSky () {}
void R_Init () {}
void M_Menu_Quit_f () {}
void M_Init () {}
void Key_WriteBindings () {}
void Key_Init () {}
void IN_Init () {}
void IN_Shutdown () {}
void IN_Commands () {}
void Draw_Init () {}
void Draw_BeginDisc () {}
void Draw_EndDisc () {}
void D_FlushCaches () {}
void Chase_Init () {}
void CDAudio_Update () {}
void CDAudio_Shutdown () {}
int  CDAudio_Init () { return 0; }
