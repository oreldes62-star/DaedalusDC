#define TEST_DISABLE_REG_FUNCS //return PATCH_RET_NOT_PROCESSED;



u32 Patch___osDisableInt_Mario()
{
TEST_DISABLE_REG_FUNCS
	u32 dwCurrSR = g_qwCPR[0][C0_SR]._u32[0];

	g_qwCPR[0][C0_SR]._u64 = dwCurrSR & ~SR_IE;
	gGPR[REG_v0]._u64 = dwCurrSR & SR_IE;

	return PATCH_RET_JR_RA;
}

u32 Patch___osDisableInt_Zelda()
{
TEST_DISABLE_REG_FUNCS
	// Same as the above
	u32 dwCurrSR = g_qwCPR[0][C0_SR]._u32[0];

	g_qwCPR[0][C0_SR]._u64 = dwCurrSR & ~SR_IE;
	gGPR[REG_v0]._u64 = dwCurrSR & SR_IE;

	return PATCH_RET_JR_RA;
}

u32 Patch___osRestoreInt()
{
TEST_DISABLE_REG_FUNCS
	g_qwCPR[0][C0_SR]._u64 |= gGPR[REG_a0]._u64;

	// Do this check?
	/*if (gGPR[REG_a0] & SR_IE) {
		if (gGPR[REG_a0] & CAUSE_IPMASK) {
			CPU_AddJob(CPU_CHECK_INTERRUPTS);
		} 
	}*/

	return PATCH_RET_JR_RA;
}


u32 Patch_osGetCount()
{
TEST_DISABLE_REG_FUNCS
	// Why is this 32bit? See R4300.cpp
	gGPR[REG_v0]._s64 = (s64)g_qwCPR[0][C0_COUNT]._s32[0];	

	return PATCH_RET_JR_RA;
}


u32 Patch___osGetCause()
{
TEST_DISABLE_REG_FUNCS
	// Why is this 32bit? See R4300.cpp
	gGPR[REG_v0]._s64 = (s64)g_qwCPR[0][C0_CAUSE]._s32[0];

	return PATCH_RET_JR_RA;
}


u32 Patch___osSetCompare()
{
TEST_DISABLE_REG_FUNCS

	CPU_SetCompare(gGPR[REG_a0]._u64);

	return PATCH_RET_JR_RA;
}


u32 Patch___osSetSR()
{
TEST_DISABLE_REG_FUNCS

	R4300_SetSR(gGPR[REG_a0]._u32[0]);

	//DBGConsole_Msg(0, "__osSetSR()");
	
	return PATCH_RET_JR_RA;
}

u32 Patch___osGetSR()
{
TEST_DISABLE_REG_FUNCS
	// Why is this 32bit?
	gGPR[REG_v0]._s64 = (s64)g_qwCPR[0][C0_SR]._s32[0];

	//DBGConsole_Msg(0, "__osGetSR()");
	
	return PATCH_RET_JR_RA;
}

u32 Patch___osSetFpcCsr()
{
TEST_DISABLE_REG_FUNCS
	// Why is the CFC1 32bit?
	gGPR[REG_v0]._s64 = (s64)g_qwCCR[1][31]._s32[0];
	g_qwCCR[1][31] = gGPR[REG_a0];
	
	DBGConsole_Msg(0, "__osSetFpcCsr()");

	return PATCH_RET_JR_RA;
}

