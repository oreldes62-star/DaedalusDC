#define TEST_DISABLE_CACHE_FUNCS //return PATCH_RET_NOT_PROCESSED;



u32 Patch_osInvalICache_Mario()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osInvalICache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}
u32 Patch_osInvalICache_Rugrats()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osInvalICache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}	


u32 Patch_osInvalDCache_Mario()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osInvalDCache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}
u32 Patch_osInvalDCache_Rugrats()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osInvalDCache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}	


u32 Patch_osWritebackDCache_Mario()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osWritebackDCache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}
u32 Patch_osWritebackDCache_Rugrats()
{
TEST_DISABLE_CACHE_FUNCS
	//u32 dwP = gGPR[REG_a0]._u32[0];
	//u32 dwLen = gGPR[REG_a1]._u32[0];

	//DBGConsole_Msg(0, "osWritebackDCache(0x%08x, %d)", dwP, dwLen);

	return PATCH_RET_JR_RA;
}	


u32 Patch_osWritebackDCacheAll()
{
TEST_DISABLE_CACHE_FUNCS
	//DBGConsole_Msg(0, "osWritebackDCacheAll()");

	return PATCH_RET_JR_RA;
}
