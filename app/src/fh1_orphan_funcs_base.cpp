// FH1-nx (base): Auto-extracted orphan & indirect-entry guest functions from ShiftGlue codegen.
// Registered at runtime via FunctionDispatcher::SetFunction() in Fh1NxApp::OnPostSetup().

#include "pinyon_shift_pch.h"
#include "fh1_orphan_funcs.h"

#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>

DECLARE_REX_FUNC(__imp__ExTerminateThread);
DECLARE_REX_FUNC(__imp__KeGetCurrentProcessType);
DECLARE_REX_FUNC(__imp__NtAllocateVirtualMemory);
DECLARE_REX_FUNC(__imp__NtFreeVirtualMemory);
DECLARE_REX_FUNC(__imp__NtQueryVirtualMemory);
DECLARE_REX_FUNC(__imp__RtlEnterCriticalSection);
DECLARE_REX_FUNC(__imp__RtlInitializeCriticalSection);
DECLARE_REX_FUNC(__imp__RtlLeaveCriticalSection);
DECLARE_REX_FUNC(__imp__RtlRaiseException);
DECLARE_REX_FUNC(__imp__XamLoaderTerminateTitle);
DECLARE_REX_FUNC(__restgprlr_19);
DECLARE_REX_FUNC(__restgprlr_20);
DECLARE_REX_FUNC(__restgprlr_23);
DECLARE_REX_FUNC(__restgprlr_24);
DECLARE_REX_FUNC(__restgprlr_26);
DECLARE_REX_FUNC(__restgprlr_27);
DECLARE_REX_FUNC(__restgprlr_28);
DECLARE_REX_FUNC(__restgprlr_29);
DECLARE_REX_FUNC(rexcrt_memcpy);
DECLARE_REX_FUNC(rexcrt_memmove);
DECLARE_REX_FUNC(rexcrt_memset);
DECLARE_REX_FUNC(sub_823E494C);
DECLARE_REX_FUNC(sub_823E8440);
DECLARE_REX_FUNC(sub_823E8C58);
DECLARE_REX_FUNC(sub_823E9C0C);
DECLARE_REX_FUNC(sub_823E9C38);
DECLARE_REX_FUNC(sub_823EF7E4);
DECLARE_REX_FUNC(sub_823F3138);
DECLARE_REX_FUNC(sub_823FD208);
DECLARE_REX_FUNC(sub_82408400);
DECLARE_REX_FUNC(sub_8240AAE4);
DECLARE_REX_FUNC(sub_82450B50);
DECLARE_REX_FUNC(sub_824516F8);
DECLARE_REX_FUNC(sub_824530B0);
DECLARE_REX_FUNC(sub_8245BEE4);
DECLARE_REX_FUNC(sub_8246E970);
DECLARE_REX_FUNC(sub_82470580);
DECLARE_REX_FUNC(sub_82470CB0);
DECLARE_REX_FUNC(sub_82474D0C);
DECLARE_REX_FUNC(sub_82479E28);
DECLARE_REX_FUNC(sub_8249E5DC);
DECLARE_REX_FUNC(sub_8249EA4C);
DECLARE_REX_FUNC(sub_824A2A74);
DECLARE_REX_FUNC(sub_824A2AFC);
DECLARE_REX_FUNC(sub_824A2B1C);
DECLARE_REX_FUNC(sub_824A2B3C);
DECLARE_REX_FUNC(sub_824A2B5C);
DECLARE_REX_FUNC(sub_824A2B80);
DECLARE_REX_FUNC(sub_824A2BA8);
DECLARE_REX_FUNC(sub_824A2BD0);
DECLARE_REX_FUNC(sub_824A2C58);
DECLARE_REX_FUNC(sub_824A2C80);
DECLARE_REX_FUNC(sub_824A2CA8);
DECLARE_REX_FUNC(sub_824A2CD0);
DECLARE_REX_FUNC(sub_824A2CF8);
DECLARE_REX_FUNC(sub_824A2D20);
DECLARE_REX_FUNC(sub_824A2D4C);
DECLARE_REX_FUNC(sub_824A2D6C);
DECLARE_REX_FUNC(sub_824A2DD0);
DECLARE_REX_FUNC(sub_824A2DF4);
DECLARE_REX_FUNC(sub_824A2E14);
DECLARE_REX_FUNC(sub_824A2E34);
DECLARE_REX_FUNC(sub_824A2E54);
DECLARE_REX_FUNC(sub_824A2E74);
DECLARE_REX_FUNC(sub_824A2E94);
DECLARE_REX_FUNC(sub_824A2EB4);
DECLARE_REX_FUNC(sub_824A2ED4);
DECLARE_REX_FUNC(sub_824A2EF4);
DECLARE_REX_FUNC(sub_824A2F14);
DECLARE_REX_FUNC(sub_824A2F34);
DECLARE_REX_FUNC(sub_824A2F60);
DECLARE_REX_FUNC(sub_824A2F84);
DECLARE_REX_FUNC(sub_824A2FA4);
DECLARE_REX_FUNC(sub_824A2FC4);
DECLARE_REX_FUNC(sub_824A2FE4);
DECLARE_REX_FUNC(sub_824A3004);
DECLARE_REX_FUNC(sub_824A3024);
DECLARE_REX_FUNC(sub_824A3044);
DECLARE_REX_FUNC(sub_824A3064);
DECLARE_REX_FUNC(sub_824A3088);
DECLARE_REX_FUNC(sub_824A31D8);
DECLARE_REX_FUNC(sub_824A3904);
DECLARE_REX_FUNC(sub_824A5988);
DECLARE_REX_FUNC(sub_824A6D60);
DECLARE_REX_FUNC(sub_824A72F8);
DECLARE_REX_FUNC(sub_824E55AC);
DECLARE_REX_FUNC(sub_824E761C);
DECLARE_REX_FUNC(sub_824E9CDC);
DECLARE_REX_FUNC(sub_824EB270);
DECLARE_REX_FUNC(sub_8252FD48);
DECLARE_REX_FUNC(sub_82559F28);
DECLARE_REX_FUNC(sub_82589608);
DECLARE_REX_FUNC(sub_8258A154);
DECLARE_REX_FUNC(sub_825C7E14);
DECLARE_REX_FUNC(sub_825C7E40);
DECLARE_REX_FUNC(sub_825D5E98);
DECLARE_REX_FUNC(sub_825F48E8);
DECLARE_REX_FUNC(sub_82611B7C);
DECLARE_REX_FUNC(sub_82615588);
DECLARE_REX_FUNC(sub_82629AB8);
DECLARE_REX_FUNC(sub_82642914);
DECLARE_REX_FUNC(sub_82646F74);
DECLARE_REX_FUNC(sub_8264817C);
DECLARE_REX_FUNC(sub_8266B230);
DECLARE_REX_FUNC(sub_8267181C);
DECLARE_REX_FUNC(sub_82677B80);
DECLARE_REX_FUNC(sub_8269B640);
DECLARE_REX_FUNC(sub_8269B660);
DECLARE_REX_FUNC(sub_8269C588);
DECLARE_REX_FUNC(sub_8269C5C0);
DECLARE_REX_FUNC(sub_8269E6E8);
DECLARE_REX_FUNC(sub_826DB890);
DECLARE_REX_FUNC(sub_826E0DA8);
DECLARE_REX_FUNC(sub_8271B268);
DECLARE_REX_FUNC(sub_8272752C);
DECLARE_REX_FUNC(sub_82762EC4);
DECLARE_REX_FUNC(sub_82763C10);
DECLARE_REX_FUNC(sub_82763F28);
DECLARE_REX_FUNC(sub_827A87E8);
DECLARE_REX_FUNC(sub_827A87F8);
DECLARE_REX_FUNC(sub_827D6118);
DECLARE_REX_FUNC(sub_827DE770);
DECLARE_REX_FUNC(sub_827E8B28);
DECLARE_REX_FUNC(sub_827E8E3C);
DECLARE_REX_FUNC(sub_827EA910);
DECLARE_REX_FUNC(sub_828081AC);
DECLARE_REX_FUNC(sub_828081D4);
DECLARE_REX_FUNC(sub_828082BC);
DECLARE_REX_FUNC(sub_828082E4);
DECLARE_REX_FUNC(sub_8280858C);
DECLARE_REX_FUNC(sub_82826650);
DECLARE_REX_FUNC(sub_828270A0);
DECLARE_REX_FUNC(sub_82827154);
DECLARE_REX_FUNC(sub_82827188);
DECLARE_REX_FUNC(sub_82827B6C);
DECLARE_REX_FUNC(sub_8282DC20);
DECLARE_REX_FUNC(sub_8282E550);
DECLARE_REX_FUNC(sub_82831F50);
DECLARE_REX_FUNC(sub_8284EF84);
DECLARE_REX_FUNC(sub_8284EFE8);
DECLARE_REX_FUNC(sub_8284F010);
DECLARE_REX_FUNC(sub_8284F038);
DECLARE_REX_FUNC(sub_82855C84);
DECLARE_REX_FUNC(sub_82855CD8);
DECLARE_REX_FUNC(sub_82865CB0);
DECLARE_REX_FUNC(sub_82865D48);
DECLARE_REX_FUNC(sub_82865FD0);
DECLARE_REX_FUNC(sub_8286D4C8);
DECLARE_REX_FUNC(sub_8286D69C);
DECLARE_REX_FUNC(sub_828818C8);
DECLARE_REX_FUNC(sub_82882A24);
DECLARE_REX_FUNC(sub_82883118);
DECLARE_REX_FUNC(sub_82883134);
DECLARE_REX_FUNC(sub_82887CEC);
DECLARE_REX_FUNC(sub_82887D4C);
DECLARE_REX_FUNC(sub_82887DAC);
DECLARE_REX_FUNC(sub_82887E0C);
DECLARE_REX_FUNC(sub_82887E6C);
DECLARE_REX_FUNC(sub_828B190C);
DECLARE_REX_FUNC(sub_828C7B98);
DECLARE_REX_FUNC(sub_828C9944);
DECLARE_REX_FUNC(sub_828CA928);
DECLARE_REX_FUNC(sub_828E35AC);
DECLARE_REX_FUNC(sub_8299263C);
DECLARE_REX_FUNC(sub_82999EBC);
DECLARE_REX_FUNC(sub_82999EF8);
DECLARE_REX_FUNC(sub_829A7C6C);
DECLARE_REX_FUNC(sub_829A8534);
DECLARE_REX_FUNC(sub_829C3B08);
DECLARE_REX_FUNC(sub_829C3B28);
DECLARE_REX_FUNC(sub_829E6D90);
DECLARE_REX_FUNC(sub_829FC8A4);
DECLARE_REX_FUNC(sub_82A1A91C);
DECLARE_REX_FUNC(sub_82A1F3A4);
DECLARE_REX_FUNC(sub_82A445D0);
DECLARE_REX_FUNC(sub_82A447A8);
DECLARE_REX_FUNC(sub_82A447B8);
DECLARE_REX_FUNC(sub_82A6F0B0);
DECLARE_REX_FUNC(sub_82A6FD68);
DECLARE_REX_FUNC(sub_82A710E8);
DECLARE_REX_FUNC(sub_82A71890);
DECLARE_REX_FUNC(sub_82A72474);
DECLARE_REX_FUNC(sub_82A725EC);
DECLARE_REX_FUNC(sub_82A72630);
DECLARE_REX_FUNC(sub_82A7D458);
DECLARE_REX_FUNC(sub_82A7E8F0);
DECLARE_REX_FUNC(sub_82A7FE00);
DECLARE_REX_FUNC(sub_82A84DC0);
DECLARE_REX_FUNC(sub_82A8B9E4);
DECLARE_REX_FUNC(sub_82A8C588);
DECLARE_REX_FUNC(sub_82A8CEEC);
DECLARE_REX_FUNC(sub_82A8CF04);
DECLARE_REX_FUNC(sub_82A92BF8);
DECLARE_REX_FUNC(sub_82A93644);
DECLARE_REX_FUNC(sub_82A95C78);
DECLARE_REX_FUNC(sub_82A95CF0);
DECLARE_REX_FUNC(sub_82A95D68);
DECLARE_REX_FUNC(sub_82A9611C);
DECLARE_REX_FUNC(sub_82A96414);
DECLARE_REX_FUNC(sub_82A96A48);
DECLARE_REX_FUNC(sub_82A96C68);
DECLARE_REX_FUNC(sub_82A96E20);
DECLARE_REX_FUNC(sub_82A96E98);
DECLARE_REX_FUNC(sub_82A98470);
DECLARE_REX_FUNC(sub_82A9893C);
DECLARE_REX_FUNC(sub_82A98B88);
DECLARE_REX_FUNC(sub_82A99634);
DECLARE_REX_FUNC(sub_82A99714);
DECLARE_REX_FUNC(sub_82A9E608);
DECLARE_REX_FUNC(sub_82A9EB00);
DECLARE_REX_FUNC(sub_82A9FE78);
DECLARE_REX_FUNC(sub_82AA2A50);
DECLARE_REX_FUNC(sub_82AA2C38);
DECLARE_REX_FUNC(sub_82AA2F94);
DECLARE_REX_FUNC(sub_82AA3054);
DECLARE_REX_FUNC(sub_82AA3550);
DECLARE_REX_FUNC(sub_82AA35A0);
DECLARE_REX_FUNC(sub_82AA9B98);
DECLARE_REX_FUNC(sub_82AAAF84);
DECLARE_REX_FUNC(sub_82AAB078);
DECLARE_REX_FUNC(sub_82AAB2EC);
DECLARE_REX_FUNC(sub_82AAC32C);
DECLARE_REX_FUNC(sub_82AAC3EC);
DECLARE_REX_FUNC(sub_82AAC9E8);
DECLARE_REX_FUNC(sub_82AADB8C);
DECLARE_REX_FUNC(sub_82AADBB4);
DECLARE_REX_FUNC(sub_82AAFD58);
DECLARE_REX_FUNC(sub_82AAFD7C);
DECLARE_REX_FUNC(sub_82AB0C60);
DECLARE_REX_FUNC(sub_82AB341C);
DECLARE_REX_FUNC(sub_82AB3AA0);
DECLARE_REX_FUNC(sub_82AB40B8);
DECLARE_REX_FUNC(sub_82AB415C);
DECLARE_REX_FUNC(sub_82AB4588);
DECLARE_REX_FUNC(sub_82AB4660);
DECLARE_REX_FUNC(sub_82AB4740);
DECLARE_REX_FUNC(sub_82AB4F68);
DECLARE_REX_FUNC(sub_82AB5660);
DECLARE_REX_FUNC(sub_82AB5808);
DECLARE_REX_FUNC(sub_82AB65D8);
DECLARE_REX_FUNC(sub_82AB6990);
DECLARE_REX_FUNC(sub_82AB6A30);
DECLARE_REX_FUNC(sub_82AB6CD8);
DECLARE_REX_FUNC(sub_82AB6E00);
DECLARE_REX_FUNC(sub_82AB74EC);
DECLARE_REX_FUNC(sub_82AB751C);
DECLARE_REX_FUNC(sub_82AB97AC);
DECLARE_REX_FUNC(sub_82AB97E4);
DECLARE_REX_FUNC(sub_82AB9A04);
DECLARE_REX_FUNC(sub_82AB9A78);
DECLARE_REX_FUNC(sub_82ABAD88);
DECLARE_REX_FUNC(sub_82AE321C);
DECLARE_REX_FUNC(sub_82AE3380);
DECLARE_REX_FUNC(sub_82AEABE8);
DECLARE_REX_FUNC(sub_82AEF61C);
DECLARE_REX_FUNC(sub_82AFAAD0);
DECLARE_REX_FUNC(sub_82B3B9E4);
DECLARE_REX_FUNC(sub_82B3B9F8);
DECLARE_REX_FUNC(sub_82B570E8);
DECLARE_REX_FUNC(sub_82B5CC84);
DECLARE_REX_FUNC(sub_82B708A8);
DECLARE_REX_FUNC(sub_82BA8D78);
DECLARE_REX_FUNC(sub_82BAE6D8);
DECLARE_REX_FUNC(sub_82BD59A8);
DECLARE_REX_FUNC(sub_82C09DC8);
DECLARE_REX_FUNC(sub_82C09FAC);
DECLARE_REX_FUNC(sub_82C0BF7C);
DECLARE_REX_FUNC(sub_82C0CB48);
DECLARE_REX_FUNC(sub_82C0D5BC);
DECLARE_REX_FUNC(sub_82C0E400);
DECLARE_REX_FUNC(sub_82C40DF8);
DECLARE_REX_FUNC(sub_82C4C6D0);
DECLARE_REX_FUNC(sub_82C519F0);
DECLARE_REX_FUNC(sub_82C51A30);
DECLARE_REX_FUNC(sub_82C51A58);
DECLARE_REX_FUNC(sub_82C51A80);
DECLARE_REX_FUNC(sub_82C51AA8);
DECLARE_REX_FUNC(sub_82C5934C);
DECLARE_REX_FUNC(sub_82C600D4);
DECLARE_REX_FUNC(sub_82C60694);
DECLARE_REX_FUNC(sub_82C76794);
DECLARE_REX_FUNC(sub_82C7C600);
DECLARE_REX_FUNC(sub_82C877C0);
DECLARE_REX_FUNC(sub_82C8B580);
DECLARE_REX_FUNC(sub_82CA10C8);
DECLARE_REX_FUNC(sub_82CC48E8);
DECLARE_REX_FUNC(sub_82CECF98);
DECLARE_REX_FUNC(sub_82CECFE0);
DECLARE_REX_FUNC(sub_82CED028);
DECLARE_REX_FUNC(sub_82CED148);
DECLARE_REX_FUNC(sub_82CED190);
DECLARE_REX_FUNC(sub_82CED25C);
DECLARE_REX_FUNC(sub_82CED574);
DECLARE_REX_FUNC(sub_82CF5050);
DECLARE_REX_FUNC(sub_82CF50DC);
DECLARE_REX_FUNC(sub_82CF6588);
DECLARE_REX_FUNC(sub_82CFDA00);
DECLARE_REX_FUNC(sub_82CFDA30);
DECLARE_REX_FUNC(sub_82D46D20);
DECLARE_REX_FUNC(sub_82D56B60);
DECLARE_REX_FUNC(sub_82D594E0);
DECLARE_REX_FUNC(sub_82D93648);
DECLARE_REX_FUNC(sub_82DBDCC0);
DECLARE_REX_FUNC(sub_82DC3F00);
DECLARE_REX_FUNC(sub_82DD33D4);
DECLARE_REX_FUNC(sub_82DD3408);
DECLARE_REX_FUNC(sub_82DD3420);
DECLARE_REX_FUNC(sub_82DD3444);
DECLARE_REX_FUNC(sub_82DD3468);
DECLARE_REX_FUNC(sub_82DD39A0);
DECLARE_REX_FUNC(sub_82DDA594);
DECLARE_REX_FUNC(sub_82DF0494);
DECLARE_REX_FUNC(sub_82E07B04);
DECLARE_REX_FUNC(sub_82E327A4);
DECLARE_REX_FUNC(sub_82E3B378);
DECLARE_REX_FUNC(sub_82E4F46C);
DECLARE_REX_FUNC(sub_82E4F4D8);
DECLARE_REX_FUNC(sub_82E5B3A8);
DECLARE_REX_FUNC(sub_82E5B3D0);
DECLARE_REX_FUNC(sub_82E5B458);
DECLARE_REX_FUNC(sub_82E5B480);
DECLARE_REX_FUNC(sub_82E5B4A8);
DECLARE_REX_FUNC(sub_82E5B4D0);
DECLARE_REX_FUNC(sub_82E5B500);
DECLARE_REX_FUNC(sub_82E5B530);
DECLARE_REX_FUNC(sub_82E5B558);
DECLARE_REX_FUNC(sub_82E5B580);
DECLARE_REX_FUNC(sub_82E5B5B0);
DECLARE_REX_FUNC(sub_82E5B5D8);
DECLARE_REX_FUNC(sub_82E5B600);
DECLARE_REX_FUNC(sub_82E5B628);
DECLARE_REX_FUNC(sub_82E5B658);
DECLARE_REX_FUNC(sub_82E5B680);
DECLARE_REX_FUNC(sub_82E5B6B0);
DECLARE_REX_FUNC(sub_82E5B6E0);
DECLARE_REX_FUNC(sub_82E5B710);
DECLARE_REX_FUNC(sub_82E5B738);
DECLARE_REX_FUNC(sub_82E5B768);
DECLARE_REX_FUNC(sub_82E5B790);
DECLARE_REX_FUNC(sub_82E5C4C8);
DECLARE_REX_FUNC(sub_82E5D9B8);
DECLARE_REX_FUNC(sub_82E61FE0);
DECLARE_REX_FUNC(sub_82E6210C);
DECLARE_REX_FUNC(sub_82E6234C);
DECLARE_REX_FUNC(sub_82EC5390);
DECLARE_REX_FUNC(sub_82F037A0);
DECLARE_REX_FUNC(sub_82F2A270);
DECLARE_REX_FUNC(sub_82F2E0A0);
DECLARE_REX_FUNC(sub_82F30900);
DECLARE_REX_FUNC(sub_82F3CFA8);
DECLARE_REX_FUNC(sub_82F3DAE4);
DECLARE_REX_FUNC(sub_82F443B0);
DECLARE_REX_FUNC(sub_82F443DC);
DECLARE_REX_FUNC(sub_82F8B494);
DECLARE_REX_FUNC(sub_82F9A2DC);
DECLARE_REX_FUNC(sub_82F9A45C);
DECLARE_REX_FUNC(sub_83007B8C);
DECLARE_REX_FUNC(sub_83008EC0);
DECLARE_REX_FUNC(sub_830A6FA0);
DECLARE_REX_FUNC(sub_830A6FB0);
DECLARE_REX_FUNC(sub_830A6FD4);
DECLARE_REX_FUNC(sub_830AEE5C);
DECLARE_REX_FUNC(sub_830AEE80);
DECLARE_REX_FUNC(sub_830AEEA8);
DECLARE_REX_FUNC(sub_830B666C);
DECLARE_REX_FUNC(sub_830C48B8);
DECLARE_REX_FUNC(sub_830C48D0);
DECLARE_REX_FUNC(sub_830C6830);
DECLARE_REX_FUNC(sub_830C6C18);
DECLARE_REX_FUNC(sub_830C6CA0);
DECLARE_REX_FUNC(sub_830C6CB0);
DECLARE_REX_FUNC(sub_830E1008);
DECLARE_REX_FUNC(sub_830E2160);
DECLARE_REX_FUNC(sub_830E2190);
DECLARE_REX_FUNC(sub_830ECF20);
DECLARE_REX_FUNC(sub_830F80F8);
DECLARE_REX_FUNC(sub_830F810C);
DECLARE_REX_FUNC(sub_830F8464);
DECLARE_REX_FUNC(sub_830F85A4);
DECLARE_REX_FUNC(sub_830F8C84);
DECLARE_REX_FUNC(sub_830FDE80);
DECLARE_REX_FUNC(sub_830FDF20);
DECLARE_REX_FUNC(sub_830FDF98);
DECLARE_REX_FUNC(sub_830FE010);
DECLARE_REX_FUNC(sub_830FE088);
DECLARE_REX_FUNC(sub_830FE100);
DECLARE_REX_FUNC(sub_830FE894);
DECLARE_REX_FUNC(sub_830FEC80);
DECLARE_REX_FUNC(sub_83100484);
DECLARE_REX_FUNC(sub_831005D0);
DECLARE_REX_FUNC(sub_83100994);
DECLARE_REX_FUNC(sub_83100BE8);
DECLARE_REX_FUNC(sub_8310221C);
DECLARE_REX_FUNC(sub_831022A8);
DECLARE_REX_FUNC(sub_83102320);
DECLARE_REX_FUNC(sub_8310241C);
DECLARE_REX_FUNC(sub_83106C24);
DECLARE_REX_FUNC(sub_8312F6DC);
DECLARE_REX_FUNC(sub_8312F6EC);
DECLARE_REX_FUNC(sub_8312F720);
DECLARE_REX_FUNC(sub_8314D2D8);
DECLARE_REX_FUNC(sub_8314D350);
DECLARE_REX_FUNC(sub_8314D3C8);
DECLARE_REX_FUNC(sub_8314D440);
DECLARE_REX_FUNC(sub_8314D4B8);
DECLARE_REX_FUNC(sub_8314D5B8);
DECLARE_REX_FUNC(sub_8314DF78);
DECLARE_REX_FUNC(sub_8314E150);
DECLARE_REX_FUNC(sub_8314EDA0);
DECLARE_REX_FUNC(sub_8314F084);
DECLARE_REX_FUNC(sub_831502A0);
DECLARE_REX_FUNC(sub_83150E28);
DECLARE_REX_FUNC(sub_83150EC0);
DECLARE_REX_FUNC(sub_83150F58);
DECLARE_REX_FUNC(sub_83152A64);
DECLARE_REX_FUNC(sub_831539B0);
DECLARE_REX_FUNC(sub_83156334);
DECLARE_REX_FUNC(sub_831E79A4);
DECLARE_REX_FUNC(sub_831E7AF4);
DECLARE_REX_FUNC(sub_831ECD3C);

DEFINE_REX_FUNC(sub_823E494C) {
	REX_FUNC_PROLOGUE();
	// lis r11,-32243
	ctx.r11.s64 = -2113077248;
	// li r30,0
	ctx.r30.s64 = 0;
	// addi r3,r31,96
	ctx.r3.s64 = ctx.r31.s64 + 96;
	// addi r4,r11,32536
	ctx.r4.s64 = ctx.r11.s64 + 32536;
	// stw r30,80(r31)
	REX_STORE_U32(ctx.r31.u32 + 80, ctx.r30.u32);
	// bl 0x82a7e8f0
	ctx.lr = 0x823E4964;
	__imp__sub_82A7E8F0(ctx, base);
	// lis r11,-32202
	ctx.r11.s64 = -2110390272;
	// addi r3,r31,96
	ctx.r3.s64 = ctx.r31.s64 + 96;
	// addi r4,r11,27636
	ctx.r4.s64 = ctx.r11.s64 + 27636;
	// bl 0x82a84dc0
	ctx.lr = 0x823E4974;
	__imp__sub_82A84DC0(ctx, base);
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de5c
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_823E8C58) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_823E9C0C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_823E9C38) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_823EF7E4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82408400) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8240AAE4) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr0 = ctx.cr0;
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister temp{};
	// stw r3,88(r31)
	REX_STORE_U32(ctx.r31.u32 + 88, ctx.r3.u32);
	// lwz r27,500(r31)
	ctx.r27.u64 = REX_LOAD_U32(ctx.r31.u32 + 500);
	// lwz r29,508(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 508);
	// lwz r30,84(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// cmplwi cr6,r30,0
	cr6.compare<uint32_t>(ctx.r30.u32, 0, xer);
	// bne cr6,0x8240abdc
	if (!cr6.eq) goto loc_8240ABDC;
	// li r26,0
	ctx.r26.s64 = 0;
loc_8240AB00:
	// stw r26,88(r31)
	REX_STORE_U32(ctx.r31.u32 + 88, ctx.r26.u32);
	// cmpwi cr6,r26,100
	cr6.compare<int32_t>(ctx.r26.s32, 100, xer);
	// bge cr6,0x8240ab94
	if (!cr6.lt) goto loc_8240AB94;
	// addi r3,r31,128
	ctx.r3.s64 = ctx.r31.s64 + 128;
	// bl 0x830ecf20
	ctx.lr = 0x8240AB14;
	__imp__sub_830ECF20(ctx, base);
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r5,r29
	ctx.r5.u64 = ctx.r29.u64;
	// lwz r3,44(r27)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r27.u32 + 44);
	// li r4,4
	ctx.r4.s64 = 4;
	// bl 0x82470cb0
	ctx.lr = 0x8240AB2C;
	__imp__sub_82470CB0(ctx, base);
	// mr r30,r3
	ctx.r30.u64 = ctx.r3.u64;
	// addic r11,r3,-1
	xer.ca = ctx.r3.u32 > 0;
	ctx.r11.s64 = ctx.r3.s64 + -1;
	// stw r3,84(r31)
	REX_STORE_U32(ctx.r31.u32 + 84, ctx.r3.u32);
	// subfe r28,r11,r3
	temp.u8 = (~ctx.r11.u32 + ctx.r3.u32 < ~ctx.r11.u32) | (~ctx.r11.u32 + ctx.r3.u32 + xer.ca < xer.ca);
	ctx.r28.u64 = ~ctx.r11.u64 + ctx.r3.u64 + xer.ca;
	xer.ca = temp.u8;
	// stb r28,80(r31)
	REX_STORE_U8(ctx.r31.u32 + 80, ctx.r28.u8);
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x8240ab6c
	goto loc_8240AB6C;
loc_8240AB6C:
	// addi r3,r31,96
	ctx.r3.s64 = ctx.r31.s64 + 96;
	// bl 0x830ecf20
	ctx.lr = 0x8240AB74;
	__imp__sub_830ECF20(ctx, base);
	// clrlwi. r11,r28,24
	ctx.r11.u64 = ctx.r28.u32 & 0xFF;
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x8240ab8c
	if (cr0.eq) goto loc_8240AB8C;
	// mr r5,r30
	ctx.r5.u64 = ctx.r30.u64;
	// lwz r3,44(r27)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r27.u32 + 44);
	// li r4,0
	ctx.r4.s64 = 0;
	// bl 0x823e8440
	ctx.lr = 0x8240AB8C;
	__imp__sub_823E8440(ctx, base);
loc_8240AB8C:
	// addi r26,r26,1
	ctx.r26.s64 = ctx.r26.s64 + 1;
	// b 0x8240ab00
	goto loc_8240AB00;
loc_8240AB94:
	// lis r11,-32221
	ctx.r11.s64 = -2111635456;
	// mr r5,r29
	ctx.r5.u64 = ctx.r29.u64;
	// addi r4,r11,11036
	ctx.r4.s64 = ctx.r11.s64 + 11036;
	// addi r3,r31,160
	ctx.r3.s64 = ctx.r31.s64 + 160;
	// bl 0x824516f8
	ctx.lr = 0x8240ABA8;
	__imp__sub_824516F8(ctx, base);
	// bl 0x82479e28
	ctx.lr = 0x8240ABAC;
	__imp__sub_82479E28(ctx, base);
	// mr r28,r3
	ctx.r28.u64 = ctx.r3.u64;
	// li r5,128
	ctx.r5.s64 = 128;
	// addi r4,r31,160
	ctx.r4.s64 = ctx.r31.s64 + 160;
	// addi r3,r3,13464
	ctx.r3.s64 = ctx.r3.s64 + 13464;
	// bl 0x82a7fe00
	ctx.lr = 0x8240ABC0;
	__imp__sub_82A7FE00(ctx, base);
	// li r11,0
	ctx.r11.s64 = 0;
	// stb r11,13591(r28)
	REX_STORE_U8(ctx.r28.u32 + 13591, ctx.r11.u8);
	// bl 0x82479e28
	ctx.lr = 0x8240ABCC;
	__imp__sub_82479E28(ctx, base);
	// lis r11,-32242
	ctx.r11.s64 = -2113011712;
	// addi r4,r11,-13984
	ctx.r4.s64 = ctx.r11.s64 + -13984;
	// bl 0x82cc48e8
	ctx.lr = 0x8240ABD8;
	__imp__sub_82CC48E8(ctx, base);
	// stw r29,0(0)
	REX_STORE_U32(0, ctx.r29.u32);
loc_8240ABDC:
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,480
	ctx.r1.s64 = ctx.r31.s64 + 480;
	// b 0x82a7de50
	REX_TAIL_CALL(__restgprlr_26);
}

DEFINE_REX_FUNC(sub_82450B50) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8245BEE4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8246E970) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82470580) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82474D0C) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8249E5DC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8249EA4C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2A74) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2AFC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2B1C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2B3C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2B5C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2B80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2BA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2BD0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2C58) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2C80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2CA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2CD0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2CF8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2D20) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2D4C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2D6C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2DD0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2DF4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2E14) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2E34) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2E54) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2E74) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2E94) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2EB4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2ED4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2EF4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2F14) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2F34) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2F60) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2F84) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2FA4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2FC4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A2FE4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3004) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3024) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3044) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3064) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3088) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A31D8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A3904) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A5988) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A6D60) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824A72F8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824E55AC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824E761C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824E9CDC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_824EB270) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8252FD48) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82559F28) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82589608) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8258A154) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_825C7E14) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_825C7E40) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_825D5E98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_825F48E8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82611B7C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82615588) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82629AB8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82642914) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82646F74) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8264817C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8266B230) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8267181C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82677B80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8269B640) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8269B660) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8269C588) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8269C5C0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8269E6E8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_826DB890) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_826E0DA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8271B268) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	// lwz r11,12(r6)
	r11.u64 = REX_LOAD_U32(ctx.r6.u32 + 12);
	// cmpwi cr6,r11,1
	cr6.compare<int32_t>(r11.s32, 1, xer);
	// bne cr6,0x8271b27c
	if (!cr6.eq) goto loc_8271B27C;
	// lwz r3,364(r3)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r3.u32 + 364);
	// b 0x82883118
	REX_TAIL_CALL(__imp__sub_82883118);
loc_8271B27C:
	// lwz r11,364(r3)
	r11.u64 = REX_LOAD_U32(ctx.r3.u32 + 364);
	// lwz r11,8(r11)
	r11.u64 = REX_LOAD_U32(r11.u32 + 8);
	// cmpwi cr6,r11,0
	cr6.compare<int32_t>(r11.s32, 0, xer);
	// bnelr cr6
	if (!cr6.eq) return;
	// stb r11,0(r7)
	REX_STORE_U8(ctx.r7.u32 + 0, r11.u8);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8272752C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82762EC4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82763C10) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82763F28) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_827A87E8) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCRegister r11{};
	PPCRegister r12{};
	// lwz r12,0(r3)
	r12.u64 = REX_LOAD_U32(ctx.r3.u32 + 0);
	// lwz r11,228(r12)
	r11.u64 = REX_LOAD_U32(r12.u32 + 228);
	// mtctr r11
	ctr.u64 = r11.u64;
	// bctr 
	ctx.r11 = r11; ctx.r12 = r12;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	return;
}

DEFINE_REX_FUNC(sub_827A87F8) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCRegister r11{};
	PPCRegister r12{};
	// lwz r12,0(r3)
	r12.u64 = REX_LOAD_U32(ctx.r3.u32 + 0);
	// lwz r11,232(r12)
	r11.u64 = REX_LOAD_U32(r12.u32 + 232);
	// mtctr r11
	ctr.u64 = r11.u64;
	// bctr 
	ctx.r11 = r11; ctx.r12 = r12;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	return;
}

DEFINE_REX_FUNC(sub_827D6118) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_827DE770) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_827E8B28) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_827E8E3C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_827EA910) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828081AC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828081D4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828082BC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828082E4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8280858C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82826650) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828270A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82827154) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82827188) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82827B6C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8282DC20) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8284EF84) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8284EFE8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8284F010) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8284F038) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82855C84) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82855CD8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82865CB0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82865D48) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82865FD0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8286D4C8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8286D69C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828818C8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82882A24) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82883134) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82887CEC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82887D4C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82887DAC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82887E0C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82887E6C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828B190C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828C7B98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828C9944) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828CA928) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_828E35AC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8299263C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82999EBC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82999EF8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_829A7C6C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_829A8534) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_829C3B08) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_829C3B28) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_829FC8A4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A1A91C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A1F3A4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A447A8) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	uint32_t ea{};
	// lis r11,-32243
	r11.s64 = -2113077248;
	// addi r11,r11,26304
	r11.s64 = r11.s64 + 26304;
	// lvx128 v1,r0,r11
	ea = (r11.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)ctx.v1.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// b 0x82a445d0
	REX_TAIL_CALL(__imp__sub_82A445D0);
}

DEFINE_REX_FUNC(sub_82A447B8) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	PPCVRegister v61{};
	PPCVRegister v62{};
	PPCVRegister v63{};
	PPCRegister temp{};
	PPCVRegister vTemp{};
	uint32_t ea{};
	// addi r11,r1,-16
	r11.s64 = ctx.r1.s64 + -16;
	// lvlx128 v63,r0,r3
	temp.u32 = ctx.r3.u32;
	simde_mm_store_si128((simde__m128i*)v63.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(temp.u32 & ~0xF)), simde_mm_load_si128((simde__m128i*)&VectorMaskL[(temp.u32 & 0xF) * 16])));
	// lis r10,-32243
	ctx.r10.s64 = -2113077248;
	// vspltisw128 v62,0
	simde_mm_store_si128((simde__m128i*)v62.u32, simde_mm_set1_epi32(int(0x0)));
	// li r9,0
	ctx.r9.s64 = 0;
	// addi r10,r10,26304
	ctx.r10.s64 = ctx.r10.s64 + 26304;
	// stw r9,-16(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + -16, ctx.r9.u32);
	// lis r9,-32243
	ctx.r9.s64 = -2113077248;
	// lvlx128 v61,r0,r11
	temp.u32 = r11.u32;
	simde_mm_store_si128((simde__m128i*)v61.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(temp.u32 & ~0xF)), simde_mm_load_si128((simde__m128i*)&VectorMaskL[(temp.u32 & 0xF) * 16])));
	// vrlimi128 v63,v61,4,3
	simde_mm_store_ps(v63.f32, simde_mm_blend_ps(simde_mm_load_ps(v63.f32), simde_mm_permute_ps(simde_mm_load_ps(v61.f32), 57), 4));
	// lvx128 v0,r0,r10
	ea = (ctx.r10.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)ctx.v0.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// addi r11,r9,26256
	r11.s64 = ctx.r9.s64 + 26256;
	// lis r10,-32243
	ctx.r10.s64 = -2113077248;
	// vupkd3d128 v62,v62,0
	vTemp.u32[0] = v62.u8[3] | 0x3F800000;
	vTemp.u32[1] = v62.u8[0] | 0x3F800000;
	vTemp.u32[2] = v62.u8[1] | 0x3F800000;
	vTemp.u32[3] = v62.u8[2] | 0x3F800000;
	v62 = vTemp;
	// vperm128 v61,v63,v63,v0
	simde_mm_store_si128((simde__m128i*)v61.u8, rex::ppc::simde_mm_perm_epi8_(simde_mm_load_si128((simde__m128i*)v63.u8), simde_mm_load_si128((simde__m128i*)v63.u8), simde_mm_load_si128((simde__m128i*)ctx.v0.u8)));
	// lis r9,-32243
	ctx.r9.s64 = -2113077248;
	// addi r10,r10,26192
	ctx.r10.s64 = ctx.r10.s64 + 26192;
	// addi r9,r9,26176
	ctx.r9.s64 = ctx.r9.s64 + 26176;
	// lvx128 v63,r0,r11
	ea = (r11.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)v63.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// li r11,16
	r11.s64 = 16;
	// vcuxwfp128 v61,v61,0
	ctx.fpscr.enableFlushMode();
	simde_mm_store_ps(v61.f32, rex::ppc::simde_mm_cvtepu32_ps_(simde_mm_load_si128((simde__m128i*)v61.u32)));
	// lvx128 v0,r0,r10
	ea = (ctx.r10.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)ctx.v0.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// vmulfp128 v63,v61,v63
	simde_mm_store_ps(v63.f32, simde_mm_mul_ps(simde_mm_load_ps(v61.f32), simde_mm_load_ps(v63.f32)));
	// vperm128 v61,v63,v62,v0
	simde_mm_store_si128((simde__m128i*)v61.u8, rex::ppc::simde_mm_perm_epi8_(simde_mm_load_si128((simde__m128i*)v63.u8), simde_mm_load_si128((simde__m128i*)v62.u8), simde_mm_load_si128((simde__m128i*)ctx.v0.u8)));
	// stvx128 v61,r0,r4
	ea = (ctx.r4.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea), simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)v61.u8), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// lvx128 v0,r0,r9
	ea = (ctx.r9.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)ctx.v0.u8, simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// vperm128 v63,v63,v62,v0
	simde_mm_store_si128((simde__m128i*)v63.u8, rex::ppc::simde_mm_perm_epi8_(simde_mm_load_si128((simde__m128i*)v63.u8), simde_mm_load_si128((simde__m128i*)v62.u8), simde_mm_load_si128((simde__m128i*)ctx.v0.u8)));
	// stvx128 v63,r4,r11
	ea = (ctx.r4.u32 + r11.u32) & ~0xF;
	simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea), simde_mm_shuffle_epi8(simde_mm_load_si128((simde__m128i*)v63.u8), simde_mm_load_si128((simde__m128i*)VectorMaskL)));
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A6FD68) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	uint32_t ea{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// bl 0x831eda7c
	ctx.lr = 0x82A6FD78;
	__imp__XamLoaderTerminateTitle(ctx, base);
	// mflr r12
	r12.u64 = ctx.lr;
	// stw r12,-8(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + -8, r12.u32);
	// stwu r1,-96(r1)
	ea = -96 + ctx.r1.u32;
	REX_STACK_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// bl 0x82a6f0b0
	ctx.lr = 0x82A6FD88;
	ctx.r12 = r12;
	__imp__sub_82A6F0B0(ctx, base);
	r12 = ctx.r12;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// lwz r1,0(r1)
	ctx.r1.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 0);
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A71890) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCXERRegister xer{};
	PPCCRRegister cr0 = ctx.cr0;
	PPCCRRegister cr6 = ctx.cr6;
	// mr r30,r3
	ctx.r30.u64 = ctx.r3.u64;
	// lwz r20,340(r31)
	ctx.r20.u64 = REX_LOAD_U32(ctx.r31.u32 + 340);
	// li r21,0
	ctx.r21.s64 = 0;
	// lwz r5,324(r31)
	ctx.r5.u64 = REX_LOAD_U32(ctx.r31.u32 + 324);
	// lwz r29,316(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 316);
	// lwz r23,308(r31)
	ctx.r23.u64 = REX_LOAD_U32(ctx.r31.u32 + 308);
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// bge cr6,0x82a718b8
	if (!cr6.lt) goto loc_82A718B8;
loc_82A718B0:
	// li r3,0
	ctx.r3.s64 = 0;
	// b 0x82a71dac
	goto loc_82A71DAC;
loc_82A718B8:
	// lwz r6,332(r31)
	ctx.r6.u64 = REX_LOAD_U32(ctx.r31.u32 + 332);
	// lis r22,-31919
	ctx.r22.s64 = -2091843584;
	// lwz r11,-9092(r22)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r22.u32 + -9092);
	// rlwinm. r11,r11,0,10,10
	ctx.r11.u64 = (ctx.r11.u32 & 0x200000u);
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x82a718d0
	if (cr0.eq) goto loc_82A718D0;
	// ori r23,r23,128
	ctx.r23.u64 = ctx.r23.u64 | 128;
loc_82A718D0:
	// lwz r11,132(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a718e8
	if (!cr6.eq) goto loc_82A718E8;
	// lis r11,-31959
	ctx.r11.s64 = -2094465024;
	// lwz r11,26776(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 26776);
	// stw r11,132(r31)
	REX_STORE_U32(ctx.r31.u32 + 132, ctx.r11.u32);
loc_82A718E8:
	// lwz r11,136(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 136);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a71900
	if (!cr6.eq) goto loc_82A71900;
	// lis r11,-31959
	ctx.r11.s64 = -2094465024;
	// lwz r11,26780(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 26780);
	// stw r11,136(r31)
	REX_STORE_U32(ctx.r31.u32 + 136, ctx.r11.u32);
loc_82A71900:
	// lwz r11,140(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 140);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a71918
	if (!cr6.eq) goto loc_82A71918;
	// lis r11,-31959
	ctx.r11.s64 = -2094465024;
	// lwz r11,26788(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 26788);
	// stw r11,140(r31)
	REX_STORE_U32(ctx.r31.u32 + 140, ctx.r11.u32);
loc_82A71918:
	// lwz r11,144(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 144);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a71930
	if (!cr6.eq) goto loc_82A71930;
	// lis r11,-31959
	ctx.r11.s64 = -2094465024;
	// lwz r11,26784(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 26784);
	// stw r11,144(r31)
	REX_STORE_U32(ctx.r31.u32 + 144, ctx.r11.u32);
loc_82A71930:
	// lwz r11,148(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 148);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a71948
	if (!cr6.eq) goto loc_82A71948;
	// lis r11,32764
	ctx.r11.s64 = 2147221504;
	// ori r11,r11,65535
	ctx.r11.u64 = ctx.r11.u64 | 65535;
	// stw r11,148(r31)
	REX_STORE_U32(ctx.r31.u32 + 148, ctx.r11.u32);
loc_82A71948:
	// lwz r11,152(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 152);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// beq cr6,0x82a71960
	if (cr6.eq) goto loc_82A71960;
	// lis r10,15
	ctx.r10.s64 = 983040;
	// cmplw cr6,r11,r10
	cr6.compare<uint32_t>(ctx.r11.u32, ctx.r10.u32, xer);
	// ble cr6,0x82a71968
	if (!cr6.gt) goto loc_82A71968;
loc_82A71960:
	// lis r11,15
	ctx.r11.s64 = 983040;
	// stw r11,152(r31)
	REX_STORE_U32(ctx.r31.u32 + 152, ctx.r11.u32);
loc_82A71968:
	// cmplwi cr6,r6,0
	cr6.compare<uint32_t>(ctx.r6.u32, 0, xer);
	// lis r30,1
	ctx.r30.s64 = 65536;
	// bne cr6,0x82a719c0
	if (!cr6.eq) goto loc_82A719C0;
	// cmplwi cr6,r5,0
	cr6.compare<uint32_t>(ctx.r5.u32, 0, xer);
	// stw r30,332(r31)
	REX_STORE_U32(ctx.r31.u32 + 332, ctx.r30.u32);
	// bne cr6,0x82a71990
	if (!cr6.eq) goto loc_82A71990;
	// lis r11,64
	ctx.r11.s64 = 4194304;
	// lis r10,0
	ctx.r10.s64 = 0;
	// ori r25,r10,65535
	ctx.r25.u64 = ctx.r10.u64 | 65535;
	// b 0x82a719a0
	goto loc_82A719A0;
loc_82A71990:
	// lis r11,0
	ctx.r11.s64 = 0;
	// ori r25,r11,65535
	ctx.r25.u64 = ctx.r11.u64 | 65535;
loc_82A71998:
	// add r11,r5,r25
	ctx.r11.u64 = ctx.r5.u64 + ctx.r25.u64;
	// rlwinm r11,r11,0,0,15
	ctx.r11.u64 = (ctx.r11.u32 & 0xFFFF0000u);
loc_82A719A0:
	// stw r11,324(r31)
	REX_STORE_U32(ctx.r31.u32 + 324, ctx.r11.u32);
	// clrlwi. r11,r23,31
	ctx.r11.u64 = ctx.r23.u32 & 0x1;
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// li r24,1432
	ctx.r24.s64 = 1432;
	// cmplwi cr6,r20,0
	cr6.compare<uint32_t>(ctx.r20.u32, 0, xer);
	// bne 0x82a719f8
	if (!cr0.eq) goto loc_82A719F8;
	// beq cr6,0x82a719ec
	if (cr6.eq) goto loc_82A719EC;
	// oris r23,r23,32768
	ctx.r23.u64 = ctx.r23.u64 | 2147483648;
	// b 0x82a719fc
	goto loc_82A719FC;
loc_82A719C0:
	// lis r11,0
	ctx.r11.s64 = 0;
	// cmplwi cr6,r5,0
	cr6.compare<uint32_t>(ctx.r5.u32, 0, xer);
	// ori r25,r11,65535
	ctx.r25.u64 = ctx.r11.u64 | 65535;
	// add r11,r6,r25
	ctx.r11.u64 = ctx.r6.u64 + ctx.r25.u64;
	// rlwinm r11,r11,0,0,15
	ctx.r11.u64 = (ctx.r11.u32 & 0xFFFF0000u);
	// stw r11,332(r31)
	REX_STORE_U32(ctx.r31.u32 + 332, ctx.r11.u32);
	// bne cr6,0x82a71998
	if (!cr6.eq) goto loc_82A71998;
	// addis r11,r11,16
	ctx.r11.s64 = ctx.r11.s64 + 1048576;
	// addi r11,r11,-1
	ctx.r11.s64 = ctx.r11.s64 + -1;
	// rlwinm r11,r11,0,0,11
	ctx.r11.u64 = (ctx.r11.u32 & 0xFFF00000u);
	// b 0x82a719a0
	goto loc_82A719A0;
loc_82A719EC:
	// li r24,1460
	ctx.r24.s64 = 1460;
	// li r20,-1
	ctx.r20.s64 = -1;
	// b 0x82a719fc
	goto loc_82A719FC;
loc_82A719F8:
	// bne cr6,0x82a718b0
	if (!cr6.eq) goto loc_82A718B0;
loc_82A719FC:
	// rlwinm. r11,r23,0,12,12
	ctx.r11.u64 = (ctx.r23.u32 & 0x80000u);
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x82a71a14
	if (cr0.eq) goto loc_82A71A14;
	// bl 0x831ece5c
	ctx.lr = 0x82A71A08;
	__imp__KeGetCurrentProcessType(ctx, base);
	// cmpwi cr6,r3,1
	cr6.compare<int32_t>(ctx.r3.s32, 1, xer);
	// li r27,3
	ctx.r27.s64 = 3;
	// beq cr6,0x82a71a18
	if (cr6.eq) goto loc_82A71A18;
loc_82A71A14:
	// mr r27,r21
	ctx.r27.u64 = ctx.r21.u64;
loc_82A71A18:
	// cmplwi cr6,r29,0
	cr6.compare<uint32_t>(ctx.r29.u32, 0, xer);
	// lwz r11,164(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 164);
	// beq cr6,0x82a71b20
	if (cr6.eq) goto loc_82A71B20;
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// beq cr6,0x82a71a74
	if (cr6.eq) goto loc_82A71A74;
	// lwz r10,156(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 156);
	// cmplwi cr6,r10,0
	cr6.compare<uint32_t>(ctx.r10.u32, 0, xer);
	// beq cr6,0x82a718b0
	if (cr6.eq) goto loc_82A718B0;
	// lwz r11,160(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 160);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// beq cr6,0x82a718b0
	if (cr6.eq) goto loc_82A718B0;
	// cmplw cr6,r10,r11
	cr6.compare<uint32_t>(ctx.r10.u32, ctx.r11.u32, xer);
	// bgt cr6,0x82a718b0
	if (cr6.gt) goto loc_82A718B0;
	// rlwinm. r9,r23,0,30,30
	ctx.r9.u64 = (ctx.r23.u32 & 0x2u);
	cr0.compare<int32_t>(ctx.r9.s32, 0, xer);
	// bne 0x82a718b0
	if (!cr0.eq) goto loc_82A718B0;
	// lis r5,1
	ctx.r5.s64 = 65536;
	// stw r29,84(r31)
	REX_STORE_U32(ctx.r31.u32 + 84, ctx.r29.u32);
	// li r4,0
	ctx.r4.s64 = 0;
	// stw r11,324(r31)
	REX_STORE_U32(ctx.r31.u32 + 324, ctx.r11.u32);
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// add r28,r10,r29
	ctx.r28.u64 = ctx.r10.u64 + ctx.r29.u64;
	// bl 0x82a7f140
	ctx.lr = 0x82A71A70;
	rexcrt_memset(ctx, base);
	// b 0x82a71b10
	goto loc_82A71B10;
loc_82A71A74:
	// mr r5,r27
	ctx.r5.u64 = ctx.r27.u64;
	// addi r4,r31,96
	ctx.r4.s64 = ctx.r31.s64 + 96;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ede2c
	ctx.lr = 0x82A71A84;
	__imp__NtQueryVirtualMemory(ctx, base);
	// cmpwi r3,0
	cr0.compare<int32_t>(ctx.r3.s32, 0, xer);
	// blt 0x82a718b0
	if (cr0.lt) goto loc_82A718B0;
	// lwz r3,96(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 96);
	// cmplw cr6,r3,r29
	cr6.compare<uint32_t>(ctx.r3.u32, ctx.r29.u32, xer);
	// bne cr6,0x82a718b0
	if (!cr6.eq) goto loc_82A718B0;
	// lwz r11,112(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 112);
	// cmplw cr6,r11,r30
	cr6.compare<uint32_t>(ctx.r11.u32, ctx.r30.u32, xer);
	// beq cr6,0x82a718b0
	if (cr6.eq) goto loc_82A718B0;
	// stw r3,84(r31)
	REX_STORE_U32(ctx.r31.u32 + 84, ctx.r3.u32);
	// cmplwi cr6,r11,4096
	cr6.compare<uint32_t>(ctx.r11.u32, 4096, xer);
	// bne cr6,0x82a71b08
	if (!cr6.eq) goto loc_82A71B08;
	// lis r5,1
	ctx.r5.s64 = 65536;
	// li r4,0
	ctx.r4.s64 = 0;
	// bl 0x82a7f140
	ctx.lr = 0x82A71ABC;
	rexcrt_memset(ctx, base);
	// lwz r11,108(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 108);
	// lwz r10,84(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// mr r5,r27
	ctx.r5.u64 = ctx.r27.u64;
	// addi r4,r31,96
	ctx.r4.s64 = ctx.r31.s64 + 96;
	// add r28,r11,r10
	ctx.r28.u64 = ctx.r11.u64 + ctx.r10.u64;
	// stw r11,332(r31)
	REX_STORE_U32(ctx.r31.u32 + 332, ctx.r11.u32);
	// mr r3,r28
	ctx.r3.u64 = ctx.r28.u64;
	// bl 0x831ede2c
	ctx.lr = 0x82A71ADC;
	__imp__NtQueryVirtualMemory(ctx, base);
	// lwz r11,332(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 332);
	// cmpwi r3,0
	cr0.compare<int32_t>(ctx.r3.s32, 0, xer);
	// stw r11,324(r31)
	REX_STORE_U32(ctx.r31.u32 + 324, ctx.r11.u32);
	// blt 0x82a71b10
	if (cr0.lt) goto loc_82A71B10;
	// lwz r10,112(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 112);
	// cmplwi cr6,r10,8192
	cr6.compare<uint32_t>(ctx.r10.u32, 8192, xer);
	// bne cr6,0x82a71b10
	if (!cr6.eq) goto loc_82A71B10;
	// lwz r10,108(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 108);
	// add r11,r10,r11
	ctx.r11.u64 = ctx.r10.u64 + ctx.r11.u64;
	// stw r11,324(r31)
	REX_STORE_U32(ctx.r31.u32 + 324, ctx.r11.u32);
	// b 0x82a71b10
	goto loc_82A71B10;
loc_82A71B08:
	// mr r28,r3
	ctx.r28.u64 = ctx.r3.u64;
	// stw r30,332(r31)
	REX_STORE_U32(ctx.r31.u32 + 332, ctx.r30.u32);
loc_82A71B10:
	// mr r10,r29
	ctx.r10.u64 = ctx.r29.u64;
	// li r26,1
	ctx.r26.s64 = 1;
	// stw r29,80(r31)
	REX_STORE_U32(ctx.r31.u32 + 80, ctx.r29.u32);
	// b 0x82a71b6c
	goto loc_82A71B6C;
loc_82A71B20:
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a718b0
	if (!cr6.eq) goto loc_82A718B0;
	// lis r5,24576
	ctx.r5.s64 = 1610612736;
	// mr r7,r27
	ctx.r7.u64 = ctx.r27.u64;
	// li r6,4
	ctx.r6.s64 = 4;
	// ori r5,r5,8192
	ctx.r5.u64 = ctx.r5.u64 | 8192;
	// addi r4,r31,324
	ctx.r4.s64 = ctx.r31.s64 + 324;
	// addi r3,r31,80
	ctx.r3.s64 = ctx.r31.s64 + 80;
	// bl 0x831edddc
	ctx.lr = 0x82A71B44;
	__imp__NtAllocateVirtualMemory(ctx, base);
	// cmpwi r3,0
	cr0.compare<int32_t>(ctx.r3.s32, 0, xer);
	// blt 0x82a718b0
	if (cr0.lt) goto loc_82A718B0;
	// lwz r11,332(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 332);
	// mr r26,r21
	ctx.r26.u64 = ctx.r21.u64;
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(ctx.r11.u32, 0, xer);
	// bne cr6,0x82a71b60
	if (!cr6.eq) goto loc_82A71B60;
	// stw r30,332(r31)
	REX_STORE_U32(ctx.r31.u32 + 332, ctx.r30.u32);
loc_82A71B60:
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r10,84(r31)
	REX_STORE_U32(ctx.r31.u32 + 84, ctx.r10.u32);
	// mr r28,r10
	ctx.r28.u64 = ctx.r10.u64;
loc_82A71B6C:
	// lwz r11,84(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// cmplw cr6,r11,r28
	cr6.compare<uint32_t>(ctx.r11.u32, ctx.r28.u32, xer);
	// bne cr6,0x82a71bcc
	if (!cr6.eq) goto loc_82A71BCC;
	// lis r5,24576
	ctx.r5.s64 = 1610612736;
	// mr r7,r27
	ctx.r7.u64 = ctx.r27.u64;
	// li r6,4
	ctx.r6.s64 = 4;
	// ori r5,r5,4096
	ctx.r5.u64 = ctx.r5.u64 | 4096;
	// addi r4,r31,332
	ctx.r4.s64 = ctx.r31.s64 + 332;
	// addi r3,r31,84
	ctx.r3.s64 = ctx.r31.s64 + 84;
	// bl 0x831edddc
	ctx.lr = 0x82A71B94;
	__imp__NtAllocateVirtualMemory(ctx, base);
	// cmpwi r3,0
	cr0.compare<int32_t>(ctx.r3.s32, 0, xer);
	// bge 0x82a71bc0
	if (!cr0.lt) goto loc_82A71BC0;
	// cmplwi cr6,r29,0
	cr6.compare<uint32_t>(ctx.r29.u32, 0, xer);
	// bne cr6,0x82a718b0
	if (!cr6.eq) goto loc_82A718B0;
	// lis r5,0
	ctx.r5.s64 = 0;
	// mr r6,r27
	ctx.r6.u64 = ctx.r27.u64;
	// ori r5,r5,32768
	ctx.r5.u64 = ctx.r5.u64 | 32768;
	// addi r4,r31,324
	ctx.r4.s64 = ctx.r31.s64 + 324;
	// addi r3,r31,80
	ctx.r3.s64 = ctx.r31.s64 + 80;
	// bl 0x831eddfc
	ctx.lr = 0x82A71BBC;
	__imp__NtFreeVirtualMemory(ctx, base);
	// b 0x82a718b0
	goto loc_82A718B0;
loc_82A71BC0:
	// lwz r11,332(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 332);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// add r28,r28,r11
	ctx.r28.u64 = ctx.r28.u64 + ctx.r11.u64;
loc_82A71BCC:
	// li r8,8
	ctx.r8.s64 = 8;
	// addi r11,r10,1439
	ctx.r11.s64 = ctx.r10.s64 + 1439;
	// addi r9,r24,128
	ctx.r9.s64 = ctx.r24.s64 + 128;
	// rlwinm r11,r11,0,0,28
	ctx.r11.u64 = (ctx.r11.u32 & 0xFFFFFFF8u);
	// addi r10,r10,76
	ctx.r10.s64 = ctx.r10.s64 + 76;
	// mtctr r8
	ctr.u64 = ctx.r8.u64;
loc_82A71BE4:
	// stw r11,0(r10)
	REX_STORE_U32(ctx.r10.u32 + 0, ctx.r11.u32);
	// mr r10,r11
	ctx.r10.u64 = ctx.r11.u64;
	// addi r11,r11,16
	ctx.r11.s64 = ctx.r11.s64 + 16;
	// bdnz 0x82a71be4
	--ctr.u64;
	if (ctr.u32 != 0) goto loc_82A71BE4;
	// stw r21,0(r10)
	REX_STORE_U32(ctx.r10.u32 + 0, ctx.r21.u32);
	// mr r29,r11
	ctx.r29.u64 = ctx.r11.u64;
	// lwz r10,-9092(r22)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r22.u32 + -9092);
	// rlwinm. r10,r10,0,20,20
	ctx.r10.u64 = (ctx.r10.u32 & 0x800u);
	cr0.compare<int32_t>(ctx.r10.s32, 0, xer);
	// beq 0x82a71c2c
	if (cr0.eq) goto loc_82A71C2C;
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// addi r11,r11,7
	ctx.r11.s64 = ctx.r11.s64 + 7;
	// addi r9,r9,1548
	ctx.r9.s64 = ctx.r9.s64 + 1548;
	// rlwinm r11,r11,0,0,28
	ctx.r11.u64 = (ctx.r11.u32 & 0xFFFFFFF8u);
	// stw r11,380(r10)
	REX_STORE_U32(ctx.r10.u32 + 380, ctx.r11.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r10,380(r11)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r11.u32 + 380);
	// addi r29,r10,1548
	ctx.r29.s64 = ctx.r10.s64 + 1548;
	// b 0x82a71c30
	goto loc_82A71C30;
loc_82A71C2C:
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
loc_82A71C30:
	// addi r10,r9,15
	ctx.r10.s64 = ctx.r9.s64 + 15;
	// lis r9,-4353
	ctx.r9.s64 = -285278208;
	// rlwinm r30,r10,0,0,27
	ctx.r30.u64 = (ctx.r10.u32 & 0xFFFFFFF0u);
	// li r10,1
	ctx.r10.s64 = 1;
	// rlwinm r8,r30,28,16,31
	ctx.r8.u64 = ((ctx.r30.u32 >> 4) & 0xFFFFu);
	// ori r9,r9,61183
	ctx.r9.u64 = ctx.r9.u64 | 61183;
	// sth r8,0(r11)
	REX_STORE_U16(ctx.r11.u32 + 0, ctx.r8.u16);
	// lis r12,24577
	ctx.r12.s64 = 1610678272;
	// ori r12,r12,125
	ctx.r12.u64 = ctx.r12.u64 | 125;
	// and r11,r23,r12
	ctx.r11.u64 = ctx.r23.u64 & ctx.r12.u64;
	// lwz r8,80(r31)
	ctx.r8.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stb r10,5(r8)
	REX_STORE_U8(ctx.r8.u32 + 5, ctx.r10.u8);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r9,16(r10)
	REX_STORE_U32(ctx.r10.u32 + 16, ctx.r9.u32);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r23,20(r10)
	REX_STORE_U32(ctx.r10.u32 + 20, ctx.r23.u32);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r11,24(r10)
	REX_STORE_U32(ctx.r10.u32 + 24, ctx.r11.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// sth r25,368(r11)
	REX_STORE_U16(ctx.r11.u32 + 368, ctx.r25.u16);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// subf r10,r11,r29
	ctx.r10.u64 = ctx.r29.u64 - ctx.r11.u64;
	// sth r10,58(r11)
	REX_STORE_U16(ctx.r11.u32 + 58, ctx.r10.u16);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r21,60(r11)
	REX_STORE_U32(ctx.r11.u32 + 60, ctx.r21.u32);
	// bl 0x831ece5c
	ctx.lr = 0x82A71C98;
	__imp__KeGetCurrentProcessType(ctx, base);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// li r11,128
	ctx.r11.s64 = 128;
	// stb r3,379(r10)
	REX_STORE_U8(ctx.r10.u32 + 379, ctx.r3.u8);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// mtctr r11
	ctr.u64 = ctx.r11.u64;
	// stw r27,1424(r10)
	REX_STORE_U32(ctx.r10.u32 + 1424, ctx.r27.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// addi r11,r11,384
	ctx.r11.s64 = ctx.r11.s64 + 384;
loc_82A71CB8:
	// stw r11,0(r11)
	REX_STORE_U32(ctx.r11.u32 + 0, ctx.r11.u32);
	// stw r11,4(r11)
	REX_STORE_U32(ctx.r11.u32 + 4, ctx.r11.u32);
	// addi r11,r11,8
	ctx.r11.s64 = ctx.r11.s64 + 8;
	// bdnz 0x82a71cb8
	--ctr.u64;
	if (ctr.u32 != 0) goto loc_82A71CB8;
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// cmpwi cr6,r20,-1
	cr6.compare<int32_t>(ctx.r20.s32, -1, xer);
	// addi r11,r10,88
	ctx.r11.s64 = ctx.r10.s64 + 88;
	// stw r11,88(r10)
	REX_STORE_U32(ctx.r10.u32 + 88, ctx.r11.u32);
	// stw r11,92(r10)
	REX_STORE_U32(ctx.r10.u32 + 92, ctx.r11.u32);
	// bne cr6,0x82a71cec
	if (!cr6.eq) goto loc_82A71CEC;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// mr r20,r29
	ctx.r20.u64 = ctx.r29.u64;
	// bl 0x831ecfbc
	ctx.lr = 0x82A71CEC;
	__imp__RtlInitializeCriticalSection(ctx, base);
loc_82A71CEC:
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// mr r8,r28
	ctx.r8.u64 = ctx.r28.u64;
	// mr r6,r26
	ctx.r6.u64 = ctx.r26.u64;
	// li r5,0
	ctx.r5.s64 = 0;
	// stw r20,1408(r11)
	REX_STORE_U32(ctx.r11.u32 + 1408, ctx.r20.u32);
	// lwz r11,324(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 324);
	// lwz r3,80(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// add r4,r30,r3
	ctx.r4.u64 = ctx.r30.u64 + ctx.r3.u64;
	// lwz r7,84(r31)
	ctx.r7.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// add r9,r7,r11
	ctx.r9.u64 = ctx.r7.u64 + ctx.r11.u64;
	// bl 0x82a710e8
	ctx.lr = 0x82A71D18;
	__imp__sub_82A710E8(ctx, base);
	// cmplwi r3,0
	cr0.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq 0x82a718b0
	if (cr0.eq) goto loc_82A718B0;
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// rlwinm. r10,r23,0,15,15
	ctx.r10.u64 = (ctx.r23.u32 & 0x10000u);
	cr0.compare<int32_t>(ctx.r10.s32, 0, xer);
	// sth r21,56(r11)
	REX_STORE_U16(ctx.r11.u32 + 56, ctx.r21.u16);
	// lwz r11,132(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r11,32(r10)
	REX_STORE_U32(ctx.r10.u32 + 32, ctx.r11.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r10,136(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 136);
	// stw r10,36(r11)
	REX_STORE_U32(ctx.r11.u32 + 36, ctx.r10.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r10,140(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 140);
	// rlwinm r10,r10,28,4,31
	ctx.r10.u64 = (ctx.r10.u32 >> 4);
	// stw r10,40(r11)
	REX_STORE_U32(ctx.r11.u32 + 40, ctx.r10.u32);
	// lwz r11,144(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 144);
	// rlwinm r11,r11,28,4,31
	ctx.r11.u64 = (ctx.r11.u32 >> 4);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r11,44(r10)
	REX_STORE_U32(ctx.r10.u32 + 44, ctx.r11.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r10,148(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 148);
	// stw r10,52(r11)
	REX_STORE_U32(ctx.r11.u32 + 52, ctx.r10.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r10,152(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 152);
	// addi r10,r10,15
	ctx.r10.s64 = ctx.r10.s64 + 15;
	// rlwinm r10,r10,28,4,31
	ctx.r10.u64 = (ctx.r10.u32 >> 4);
	// stw r10,28(r11)
	REX_STORE_U32(ctx.r11.u32 + 28, ctx.r10.u32);
	// lwz r11,164(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 164);
	// lwz r10,80(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r11,1412(r10)
	REX_STORE_U32(ctx.r10.u32 + 1412, ctx.r11.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// li r10,31
	ctx.r10.s64 = 31;
	// li r9,-16
	ctx.r9.s64 = -16;
	// stw r10,80(r11)
	REX_STORE_U32(ctx.r11.u32 + 80, ctx.r10.u32);
	// lwz r11,80(r31)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// stw r9,84(r11)
	REX_STORE_U32(ctx.r11.u32 + 84, ctx.r9.u32);
	// lwz r3,80(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
loc_82A71DAC:
	// addi r1,r31,288
	ctx.r1.s64 = ctx.r31.s64 + 288;
	// b 0x82a7de38
	REX_TAIL_CALL(__restgprlr_20);
}

DEFINE_REX_FUNC(sub_82A72474) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr0 = ctx.cr0;
	PPCCRRegister cr6 = ctx.cr6;
	// lwz r30,124(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 124);
	// lbz r11,5(r30)
	ctx.r11.u64 = REX_LOAD_U8(ctx.r30.u32 + 5);
	// andi. r11,r11,253
	ctx.r11.u64 = ctx.r11.u64 & 253;
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// stb r11,5(r30)
	REX_STORE_U8(ctx.r30.u32 + 5, ctx.r11.u8);
	// li r19,0
	ctx.r19.s64 = 0;
	// lwz r26,364(r31)
	ctx.r26.u64 = REX_LOAD_U32(ctx.r31.u32 + 364);
	// li r22,1
	ctx.r22.s64 = 1;
	// lwz r20,356(r31)
	ctx.r20.u64 = REX_LOAD_U32(ctx.r31.u32 + 356);
	// lwz r23,348(r31)
	ctx.r23.u64 = REX_LOAD_U32(ctx.r31.u32 + 348);
	// lwz r27,340(r31)
	ctx.r27.u64 = REX_LOAD_U32(ctx.r31.u32 + 340);
	// lwz r21,84(r31)
	ctx.r21.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// lwz r24,80(r31)
	ctx.r24.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r25,92(r31)
	ctx.r25.u64 = REX_LOAD_U32(ctx.r31.u32 + 92);
	// b 0x82a724c4
	goto loc_82A724C4;
loc_82A724C4:
	// mr r5,r26
	ctx.r5.u64 = ctx.r26.u64;
	// rlwinm r4,r23,0,29,27
	ctx.r4.u64 = __builtin_rotateleft64(ctx.r23.u32 | (ctx.r23.u64 << 32), 0) & 0xFFFFFFFFFFFFFFF7;
	// mr r3,r27
	ctx.r3.u64 = ctx.r27.u64;
	// bl 0x82470cb0
	ctx.lr = 0x82A724D4;
	__imp__sub_82470CB0(ctx, base);
	// mr. r29,r3
	ctx.r29.u64 = ctx.r3.u64;
	cr0.compare<int32_t>(ctx.r29.s32, 0, xer);
	// beq 0x82a725a0
	if (cr0.eq) goto loc_82A725A0;
	// lbz r10,-11(r29)
	ctx.r10.u64 = REX_LOAD_U8(ctx.r29.u32 + -11);
	// addi r11,r29,-16
	ctx.r11.s64 = ctx.r29.s64 + -16;
	// rlwinm. r9,r10,0,30,30
	ctx.r9.u64 = (ctx.r10.u32 & 0x2u);
	cr0.compare<int32_t>(ctx.r9.s32, 0, xer);
	// beq 0x82a72554
	if (cr0.eq) goto loc_82A72554;
	// rlwinm. r10,r10,0,28,28
	ctx.r10.u64 = (ctx.r10.u32 & 0x8u);
	cr0.compare<int32_t>(ctx.r10.s32, 0, xer);
	// beq 0x82a72500
	if (cr0.eq) goto loc_82A72500;
	// addi r11,r11,-32
	ctx.r11.s64 = ctx.r11.s64 + -32;
	// addi r10,r11,8
	ctx.r10.s64 = ctx.r11.s64 + 8;
	// b 0x82a72510
	goto loc_82A72510;
loc_82A72500:
	// lhz r10,0(r11)
	ctx.r10.u64 = REX_LOAD_U16(ctx.r11.u32 + 0);
	// rotlwi r10,r10,4
	ctx.r10.u64 = __builtin_rotateleft32(ctx.r10.u32, 4);
	// add r11,r10,r11
	ctx.r11.u64 = ctx.r10.u64 + ctx.r11.u64;
	// addi r10,r11,-16
	ctx.r10.s64 = ctx.r11.s64 + -16;
loc_82A72510:
	// lbz r11,5(r30)
	ctx.r11.u64 = REX_LOAD_U8(ctx.r30.u32 + 5);
	// rlwinm. r9,r11,0,30,30
	ctx.r9.u64 = (ctx.r11.u32 & 0x2u);
	cr0.compare<int32_t>(ctx.r9.s32, 0, xer);
	// beq 0x82a7254c
	if (cr0.eq) goto loc_82A7254C;
	// rlwinm. r11,r11,0,28,28
	ctx.r11.u64 = (ctx.r11.u32 & 0x8u);
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x82a72530
	if (cr0.eq) goto loc_82A72530;
	// addi r11,r30,-32
	ctx.r11.s64 = ctx.r30.s64 + -32;
	// addi r11,r11,8
	ctx.r11.s64 = ctx.r11.s64 + 8;
	// b 0x82a72540
	goto loc_82A72540;
loc_82A72530:
	// lhz r11,0(r30)
	ctx.r11.u64 = REX_LOAD_U16(ctx.r30.u32 + 0);
	// rotlwi r11,r11,4
	ctx.r11.u64 = __builtin_rotateleft32(ctx.r11.u32, 4);
	// add r11,r11,r30
	ctx.r11.u64 = ctx.r11.u64 + ctx.r30.u64;
	// addi r11,r11,-16
	ctx.r11.s64 = ctx.r11.s64 + -16;
loc_82A72540:
	// lwz r11,4(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 4);
	// stw r11,4(r10)
	REX_STORE_U32(ctx.r10.u32 + 4, ctx.r11.u32);
	// b 0x82a72554
	goto loc_82A72554;
loc_82A7254C:
	// std r19,0(r10)
	REX_STORE_U64(ctx.r10.u32 + 0, ctx.r19.u64);
	// std r19,8(r10)
	REX_STORE_U64(ctx.r10.u32 + 8, ctx.r19.u64);
loc_82A72554:
	// cmplw cr6,r26,r25
	cr6.compare<uint32_t>(ctx.r26.u32, ctx.r25.u32, xer);
	// mr r5,r26
	ctx.r5.u64 = ctx.r26.u64;
	// blt cr6,0x82a72564
	if (cr6.lt) goto loc_82A72564;
	// mr r5,r25
	ctx.r5.u64 = ctx.r25.u64;
loc_82A72564:
	// mr r4,r20
	ctx.r4.u64 = ctx.r20.u64;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x82a7dca0
	ctx.lr = 0x82A72570;
	rexcrt_memmove(ctx, base);
	// cmplw cr6,r26,r25
	cr6.compare<uint32_t>(ctx.r26.u32, ctx.r25.u32, xer);
	// ble cr6,0x82a72590
	if (!cr6.gt) goto loc_82A72590;
	// rlwinm. r11,r23,0,28,28
	ctx.r11.u64 = (ctx.r23.u32 & 0x8u);
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x82a72590
	if (cr0.eq) goto loc_82A72590;
	// subf r5,r25,r26
	ctx.r5.u64 = ctx.r26.u64 - ctx.r25.u64;
	// li r4,0
	ctx.r4.s64 = 0;
	// add r3,r29,r25
	ctx.r3.u64 = ctx.r29.u64 + ctx.r25.u64;
	// bl 0x82a7f140
	ctx.lr = 0x82A72590;
	rexcrt_memset(ctx, base);
loc_82A72590:
	// mr r5,r20
	ctx.r5.u64 = ctx.r20.u64;
	// mr r4,r23
	ctx.r4.u64 = ctx.r23.u64;
	// mr r3,r27
	ctx.r3.u64 = ctx.r27.u64;
	// bl 0x823e8440
	ctx.lr = 0x82A725A0;
	__imp__sub_823E8440(ctx, base);
loc_82A725A0:
	// mr r20,r29
	ctx.r20.u64 = ctx.r29.u64;
	// stw r29,356(r31)
	REX_STORE_U32(ctx.r31.u32 + 356, ctx.r29.u32);
	// cmplwi cr6,r20,0
	cr6.compare<uint32_t>(ctx.r20.u32, 0, xer);
	// bne cr6,0x82a725dc
	if (!cr6.eq) goto loc_82A725DC;
	// rlwinm. r11,r23,0,29,29
	ctx.r11.u64 = (ctx.r23.u32 & 0x4u);
	cr0.compare<int32_t>(ctx.r11.s32, 0, xer);
	// beq 0x82a725dc
	if (cr0.eq) goto loc_82A725DC;
	// lis r11,-16384
	ctx.r11.s64 = -1073741824;
	// addi r3,r31,128
	ctx.r3.s64 = ctx.r31.s64 + 128;
	// ori r11,r11,23
	ctx.r11.u64 = ctx.r11.u64 | 23;
	// stw r11,128(r31)
	REX_STORE_U32(ctx.r31.u32 + 128, ctx.r11.u32);
	// stw r19,136(r31)
	REX_STORE_U32(ctx.r31.u32 + 136, ctx.r19.u32);
	// stw r22,144(r31)
	REX_STORE_U32(ctx.r31.u32 + 144, ctx.r22.u32);
	// stw r19,132(r31)
	REX_STORE_U32(ctx.r31.u32 + 132, ctx.r19.u32);
	// stw r24,148(r31)
	REX_STORE_U32(ctx.r31.u32 + 148, ctx.r24.u32);
	// bl 0x831edacc
	ctx.lr = 0x82A725DC;
	__imp__RtlRaiseException(ctx, base);
loc_82A725DC:
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x82a725f8
	goto loc_82A725F8;
loc_82A725F8:
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// addi r12,r31,320
	ctx.r12.s64 = ctx.r31.s64 + 320;
	// bl 0x82a72630
	ctx.lr = 0x82A72604;
	__imp__sub_82A72630(ctx, base);
	// lwz r3,356(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 356);
	// addi r1,r31,320
	ctx.r1.s64 = ctx.r31.s64 + 320;
	// b 0x82a7de34
	REX_TAIL_CALL(__restgprlr_19);
}

DEFINE_REX_FUNC(sub_82A725EC) {
	REX_FUNC_PROLOGUE();
	// li r11,0
	ctx.r11.s64 = 0;
	// stw r11,356(r31)
	REX_STORE_U32(ctx.r31.u32 + 356, ctx.r11.u32);
	// lwz r21,84(r31)
	ctx.r21.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// addi r12,r31,320
	ctx.r12.s64 = ctx.r31.s64 + 320;
	// bl 0x82a72630
	ctx.lr = 0x82A72604;
	__imp__sub_82A72630(ctx, base);
	// lwz r3,356(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 356);
	// addi r1,r31,320
	ctx.r1.s64 = ctx.r31.s64 + 320;
	// b 0x82a7de34
	REX_TAIL_CALL(__restgprlr_19);
}

DEFINE_REX_FUNC(sub_82A7D458) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	uint32_t ea{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// lwz r3,80(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// bl 0x831ee00c
	ctx.lr = 0x82A7D46C;
	__imp__ExTerminateThread(ctx, base);
	// mflr r12
	r12.u64 = ctx.lr;
	// stw r12,-8(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + -8, r12.u32);
	// stwu r1,-96(r1)
	ea = -96 + ctx.r1.u32;
	REX_STACK_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// bl 0x82a6f0b0
	ctx.lr = 0x82A7D47C;
	ctx.r12 = r12;
	__imp__sub_82A6F0B0(ctx, base);
	r12 = ctx.r12;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// lwz r1,0(r1)
	ctx.r1.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 0);
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A8B9E4) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	// lis r11,-16384
	ctx.r11.s64 = -1073741824;
	// ori r11,r11,23
	ctx.r11.u64 = ctx.r11.u64 | 23;
	// cmplw cr6,r3,r11
	cr6.compare<uint32_t>(ctx.r3.u32, ctx.r11.u32, xer);
	// bne cr6,0x82a8b9fc
	if (!cr6.eq) goto loc_82A8B9FC;
	// li r3,8
	ctx.r3.s64 = 8;
	// bl 0x824530b0
	ctx.lr = 0x82A8B9FC;
	__imp__sub_824530B0(ctx, base);
loc_82A8B9FC:
	// li r3,0
	ctx.r3.s64 = 0;
	// stw r3,80(r31)
	REX_STORE_U32(ctx.r31.u32 + 80, ctx.r3.u32);
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// lwz r12,-8(r1)
	ctx.r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A8CEEC) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// addi r12,r31,128
	r12.s64 = ctx.r31.s64 + 128;
	// bl 0x82a8cf04
	ctx.lr = 0x82A8CEF8;
	ctx.r12 = r12;
	__imp__sub_82A8CF04(ctx, base);
	r12 = ctx.r12;
	// lwz r3,84(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// b 0x82a7de5c
	ctx.r12 = r12;
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_82A92BF8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A93644) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	PPCRegister r12{};
	// mr r9,r3
	ctx.r9.u64 = ctx.r3.u64;
	// rlwinm r10,r11,1,0,30
	ctx.r10.u64 = ((uint32_t)(r11.u32 << 1));
	// li r3,0
	ctx.r3.s64 = 0;
	// add r8,r11,r10
	ctx.r8.u64 = r11.u64 + ctx.r10.u64;
	// rlwinm r11,r8,3,0,28
	r11.u64 = ((uint32_t)(ctx.r8.u32 << 3));
	// add r7,r11,r4
	ctx.r7.u64 = r11.u64 + ctx.r4.u64;
	// stw r9,8(r7)
	REX_STORE_U32(ctx.r7.u32 + 8, ctx.r9.u32);
	// addi r1,r1,112
	ctx.r1.s64 = ctx.r1.s64 + 112;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A95C78) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A95CF0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A95D68) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A9611C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A96414) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A96A48) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A96C68) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A96E20) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A96E98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A98470) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A9893C) {
	REX_FUNC_PROLOGUE();
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_82A98B88) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A99634) {
	REX_FUNC_PROLOGUE();
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_82A99714) {
	REX_FUNC_PROLOGUE();
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_82A9E608) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A9EB00) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82A9FE78) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA2A50) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA2C38) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA2F94) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA3054) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA3550) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA35A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AA9B98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AAAF84) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	// lwz r30,164(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 164);
	// lwz r27,180(r31)
	ctx.r27.u64 = REX_LOAD_U32(ctx.r31.u32 + 180);
	// lwz r29,80(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r28,84(r31)
	ctx.r28.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// cmplwi cr6,r27,0
	cr6.compare<uint32_t>(ctx.r27.u32, 0, xer);
	// beq cr6,0x82aaafc0
	if (cr6.eq) goto loc_82AAAFC0;
	// lwz r11,20(r30)
	r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 20);
	// cmplwi cr6,r11,16
	cr6.compare<uint32_t>(r11.u32, 16, xer);
	// blt cr6,0x82aaafb0
	if (cr6.lt) goto loc_82AAAFB0;
	// lwz r4,0(r30)
	ctx.r4.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
	// b 0x82aaafb4
	goto loc_82AAAFB4;
loc_82AAAFB0:
	// mr r4,r30
	ctx.r4.u64 = ctx.r30.u64;
loc_82AAAFB4:
	// mr r5,r27
	ctx.r5.u64 = ctx.r27.u64;
	// mr r3,r28
	ctx.r3.u64 = ctx.r28.u64;
	// bl 0x82a7d730
	ctx.lr = 0x82AAAFC0;
	rexcrt_memcpy(ctx, base);
loc_82AAAFC0:
	// lwz r11,20(r30)
	r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 20);
	// cmplwi cr6,r11,16
	cr6.compare<uint32_t>(r11.u32, 16, xer);
	// blt cr6,0x82aaafd4
	if (cr6.lt) goto loc_82AAAFD4;
	// lwz r3,0(r30)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
	// bl 0x829e6d90
	ctx.lr = 0x82AAAFD4;
	__imp__sub_829E6D90(ctx, base);
loc_82AAAFD4:
	// li r11,0
	r11.s64 = 0;
	// cmplwi cr6,r29,16
	cr6.compare<uint32_t>(ctx.r29.u32, 16, xer);
	// stb r11,0(r30)
	REX_STORE_U8(ctx.r30.u32 + 0, r11.u8);
	// stw r28,0(r30)
	REX_STORE_U32(ctx.r30.u32 + 0, ctx.r28.u32);
	// stw r29,20(r30)
	REX_STORE_U32(ctx.r30.u32 + 20, ctx.r29.u32);
	// stw r27,16(r30)
	REX_STORE_U32(ctx.r30.u32 + 16, ctx.r27.u32);
	// blt cr6,0x82aaaff4
	if (cr6.lt) goto loc_82AAAFF4;
	// mr r30,r28
	ctx.r30.u64 = ctx.r28.u64;
loc_82AAAFF4:
	// stbx r11,r30,r27
	REX_STORE_U8(ctx.r30.u32 + ctx.r27.u32, r11.u8);
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de54
	ctx.r11 = r11;
	REX_TAIL_CALL(__restgprlr_27);
}

DEFINE_REX_FUNC(sub_82AAB078) {
	REX_FUNC_PROLOGUE();
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// stw r3,84(r31)
	REX_STORE_U32(ctx.r31.u32 + 84, ctx.r3.u32);
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lis r3,-32085
	ctx.r3.s64 = -2102722560;
	// addi r3,r3,-20604
	ctx.r3.s64 = ctx.r3.s64 + -20604;
	// lwz r12,-8(r1)
	ctx.r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// b 0x82a7de54
	REX_TAIL_CALL(__restgprlr_27);
}

DEFINE_REX_FUNC(sub_82AAB2EC) {
	REX_FUNC_PROLOGUE();
	// li r3,0
	ctx.r3.s64 = 0;
	// addi r1,r31,432
	ctx.r1.s64 = ctx.r31.s64 + 432;
	// b 0x82a7de44
	REX_TAIL_CALL(__restgprlr_23);
}

DEFINE_REX_FUNC(sub_82AAC32C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AAC3EC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AAC9E8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AADB8C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AADBB4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AAFD58) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AAFD7C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB0C60) {
	REX_FUNC_PROLOGUE();
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// b 0x82a7de5c
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_82AB341C) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// lwz r10,4(r30)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r30.u32 + 4);
	// mr r11,r29
	r11.u64 = ctx.r29.u64;
	// add r9,r27,r10
	ctx.r9.u64 = ctx.r27.u64 + ctx.r10.u64;
	// subf r10,r27,r9
	ctx.r10.u64 = ctx.r9.u64 - ctx.r27.u64;
	// stw r9,4(r30)
	REX_STORE_U32(ctx.r30.u32 + 4, ctx.r9.u32);
	// cmplw cr6,r29,r10
	cr6.compare<uint32_t>(ctx.r29.u32, ctx.r10.u32, xer);
	// beq cr6,0x82ab34d8
	if (cr6.eq) goto loc_82AB34D8;
loc_82AB343C:
	// stw r25,0(r11)
	REX_STORE_U32(r11.u32 + 0, ctx.r25.u32);
	// stw r26,4(r11)
	REX_STORE_U32(r11.u32 + 4, ctx.r26.u32);
	// addi r11,r11,8
	r11.s64 = r11.s64 + 8;
	// cmplw cr6,r11,r10
	cr6.compare<uint32_t>(r11.u32, ctx.r10.u32, xer);
	// bne cr6,0x82ab343c
	if (!cr6.eq) goto loc_82AB343C;
	// b 0x82ab34d8
	goto loc_82AB34D8;
loc_82AB34D8:
	// addi r1,r31,176
	ctx.r1.s64 = ctx.r31.s64 + 176;
	// b 0x82a7de48
	ctx.r11 = r11;
	REX_TAIL_CALL(__restgprlr_24);
}

DEFINE_REX_FUNC(sub_82AB3AA0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB40B8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB415C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB4588) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB4660) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB5660) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB6E00) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	// addis r26,r25,1
	ctx.r26.s64 = ctx.r25.s64 + 65536;
	// li r27,0
	ctx.r27.s64 = 0;
	// addi r26,r26,6524
	ctx.r26.s64 = ctx.r26.s64 + 6524;
	// mr r28,r27
	ctx.r28.u64 = ctx.r27.u64;
	// lwz r11,0(r26)
	r11.u64 = REX_LOAD_U32(ctx.r26.u32 + 0);
	// cmplwi cr6,r11,0
	cr6.compare<uint32_t>(r11.u32, 0, xer);
	// ble cr6,0x82ab6f08
	if (!cr6.gt) goto loc_82AB6F08;
	// addis r29,r25,1
	ctx.r29.s64 = ctx.r25.s64 + 65536;
	// li r30,7
	ctx.r30.s64 = 7;
	// addi r29,r29,3416
	ctx.r29.s64 = ctx.r29.s64 + 3416;
loc_82AB6E28:
	// mr r6,r29
	ctx.r6.u64 = ctx.r29.u64;
	// lwz r7,512(r29)
	ctx.r7.u64 = REX_LOAD_U32(ctx.r29.u32 + 512);
	// addi r5,r29,-128
	ctx.r5.s64 = ctx.r29.s64 + -128;
	// lwz r4,-132(r29)
	ctx.r4.u64 = REX_LOAD_U32(ctx.r29.u32 + -132);
	// addi r3,r31,256
	ctx.r3.s64 = ctx.r31.s64 + 256;
	// bl 0x82ab5808
	ctx.lr = 0x82AB6E40;
	__imp__sub_82AB5808(ctx, base);
	// lwz r11,-132(r29)
	r11.u64 = REX_LOAD_U32(ctx.r29.u32 + -132);
	// addi r4,r31,256
	ctx.r4.s64 = ctx.r31.s64 + 256;
	// addi r3,r31,180
	ctx.r3.s64 = ctx.r31.s64 + 180;
	// stb r11,176(r31)
	REX_STORE_U8(ctx.r31.u32 + 176, r11.u8);
	// bl 0x8282e550
	ctx.lr = 0x82AB6E54;
	__imp__sub_8282E550(ctx, base);
	// addi r4,r31,176
	ctx.r4.s64 = ctx.r31.s64 + 176;
	// addi r3,r31,112
	ctx.r3.s64 = ctx.r31.s64 + 112;
	// bl 0x82ab6a30
	ctx.lr = 0x82AB6E60;
	__imp__sub_82AB6A30(ctx, base);
	// mr r5,r3
	ctx.r5.u64 = ctx.r3.u64;
	// addi r4,r31,112
	ctx.r4.s64 = ctx.r31.s64 + 112;
	// addi r3,r31,88
	ctx.r3.s64 = ctx.r31.s64 + 88;
	// li r6,0
	ctx.r6.s64 = 0;
	// bl 0x82ab65d8
	ctx.lr = 0x82AB6E74;
	__imp__sub_82AB65D8(ctx, base);
	// lwz r9,232(r31)
	ctx.r9.u64 = REX_LOAD_U32(ctx.r31.u32 + 232);
	// cmplwi cr6,r9,8
	cr6.compare<uint32_t>(ctx.r9.u32, 8, xer);
	// blt cr6,0x82ab6e88
	if (cr6.lt) goto loc_82AB6E88;
	// lwz r3,212(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 212);
	// bl 0x823fd208
	ctx.lr = 0x82AB6E88;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
loc_82AB6E88:
	// lwz r11,204(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 204);
	// stw r30,232(r31)
	REX_STORE_U32(ctx.r31.u32 + 232, ctx.r30.u32);
	// stw r27,228(r31)
	REX_STORE_U32(ctx.r31.u32 + 228, ctx.r27.u32);
	// cmplwi cr6,r11,8
	cr6.compare<uint32_t>(r11.u32, 8, xer);
	// sth r27,212(r31)
	REX_STORE_U16(ctx.r31.u32 + 212, ctx.r27.u16);
	// blt cr6,0x82ab6ea8
	if (cr6.lt) goto loc_82AB6EA8;
	// lwz r3,184(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 184);
	// bl 0x823fd208
	ctx.lr = 0x82AB6EA8;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
loc_82AB6EA8:
	// stw r30,204(r31)
	REX_STORE_U32(ctx.r31.u32 + 204, ctx.r30.u32);
	// stw r27,200(r31)
	REX_STORE_U32(ctx.r31.u32 + 200, ctx.r27.u32);
	// sth r27,184(r31)
	REX_STORE_U16(ctx.r31.u32 + 184, ctx.r27.u16);
	// lwz r11,308(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 308);
	// cmplwi cr6,r11,8
	cr6.compare<uint32_t>(r11.u32, 8, xer);
	// blt cr6,0x82ab6ec8
	if (cr6.lt) goto loc_82AB6EC8;
	// lwz r3,288(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 288);
	// bl 0x823fd208
	ctx.lr = 0x82AB6EC8;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
loc_82AB6EC8:
	// lwz r11,280(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 280);
	// stw r30,308(r31)
	REX_STORE_U32(ctx.r31.u32 + 308, ctx.r30.u32);
	// stw r27,304(r31)
	REX_STORE_U32(ctx.r31.u32 + 304, ctx.r27.u32);
	// cmplwi cr6,r11,8
	cr6.compare<uint32_t>(r11.u32, 8, xer);
	// sth r27,288(r31)
	REX_STORE_U16(ctx.r31.u32 + 288, ctx.r27.u16);
	// blt cr6,0x82ab6ee8
	if (cr6.lt) goto loc_82AB6EE8;
	// lwz r3,260(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 260);
	// bl 0x823fd208
	ctx.lr = 0x82AB6EE8;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
loc_82AB6EE8:
	// lwz r11,0(r26)
	r11.u64 = REX_LOAD_U32(ctx.r26.u32 + 0);
	// addi r28,r28,1
	ctx.r28.s64 = ctx.r28.s64 + 1;
	// stw r30,280(r31)
	REX_STORE_U32(ctx.r31.u32 + 280, ctx.r30.u32);
	// addi r29,r29,648
	ctx.r29.s64 = ctx.r29.s64 + 648;
	// stw r27,276(r31)
	REX_STORE_U32(ctx.r31.u32 + 276, ctx.r27.u32);
	// cmplw cr6,r28,r11
	cr6.compare<uint32_t>(ctx.r28.u32, r11.u32, xer);
	// sth r27,260(r31)
	REX_STORE_U16(ctx.r31.u32 + 260, ctx.r27.u16);
	// blt cr6,0x82ab6e28
	if (cr6.lt) goto loc_82AB6E28;
loc_82AB6F08:
	// lwz r29,64(r25)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r25.u32 + 64);
	// lwz r11,68(r25)
	r11.u64 = REX_LOAD_U32(ctx.r25.u32 + 68);
	// cmplw cr6,r29,r11
	cr6.compare<uint32_t>(ctx.r29.u32, r11.u32, xer);
	// beq cr6,0x82ab6fe4
	if (cr6.eq) goto loc_82AB6FE4;
	// lis r11,-32249
	r11.s64 = -2113470464;
	// addi r28,r11,5768
	ctx.r28.s64 = r11.s64 + 5768;
loc_82AB6F20:
	// stw r28,128(r31)
	REX_STORE_U32(ctx.r31.u32 + 128, ctx.r28.u32);
	// lwz r30,4(r29)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r29.u32 + 4);
	// cmplwi cr6,r30,0
	cr6.compare<uint32_t>(ctx.r30.u32, 0, xer);
	// stw r30,132(r31)
	REX_STORE_U32(ctx.r31.u32 + 132, ctx.r30.u32);
	// stb r27,136(r31)
	REX_STORE_U8(ctx.r31.u32 + 136, ctx.r27.u8);
	// beq cr6,0x82ab6f54
	if (cr6.eq) goto loc_82AB6F54;
	// lwz r11,0(r30)
	r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
	// addi r4,r31,136
	ctx.r4.s64 = ctx.r31.s64 + 136;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// lwz r10,0(r11)
	ctx.r10.u64 = REX_LOAD_U32(r11.u32 + 0);
	// mtctr r10
	ctr.u64 = ctx.r10.u64;
	// bctrl 
	ctx.lr = 0x82AB6F50;
	ctx.r11 = r11;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	// lwz r30,132(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
loc_82AB6F54:
	// lbz r11,20(r30)
	r11.u64 = REX_LOAD_U8(ctx.r30.u32 + 20);
	// addi r5,r31,80
	ctx.r5.s64 = ctx.r31.s64 + 80;
	// addi r4,r31,112
	ctx.r4.s64 = ctx.r31.s64 + 112;
	// clrlwi r10,r11,25
	ctx.r10.u64 = r11.u32 & 0x7F;
	// addi r3,r31,88
	ctx.r3.s64 = ctx.r31.s64 + 88;
	// stb r10,80(r31)
	REX_STORE_U8(ctx.r31.u32 + 80, ctx.r10.u8);
	// bl 0x82ab4f68
	ctx.lr = 0x82AB6F70;
	__imp__sub_82AB4F68(ctx, base);
	// lwz r11,88(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 88);
	// lwz r9,116(r31)
	ctx.r9.u64 = REX_LOAD_U32(ctx.r31.u32 + 116);
	// cmplw cr6,r11,r9
	cr6.compare<uint32_t>(r11.u32, ctx.r9.u32, xer);
	// beq cr6,0x82ab6fb0
	if (cr6.eq) goto loc_82AB6FB0;
	// addi r11,r11,16
	r11.s64 = r11.s64 + 16;
	// lhz r10,64(r11)
	ctx.r10.u64 = REX_LOAD_U16(r11.u32 + 64);
	// addi r10,r10,1
	ctx.r10.s64 = ctx.r10.s64 + 1;
	// sth r10,64(r11)
	REX_STORE_U16(r11.u32 + 64, ctx.r10.u16);
	// lwz r30,132(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// lbz r7,23(r30)
	ctx.r7.u64 = REX_LOAD_U8(ctx.r30.u32 + 23);
	// cmplwi cr6,r7,0
	cr6.compare<uint32_t>(ctx.r7.u32, 0, xer);
	// bne cr6,0x82ab6fb0
	if (!cr6.eq) goto loc_82AB6FB0;
	// lhz r10,66(r11)
	ctx.r10.u64 = REX_LOAD_U16(r11.u32 + 66);
	// addi r10,r10,1
	ctx.r10.s64 = ctx.r10.s64 + 1;
	// sth r10,66(r11)
	REX_STORE_U16(r11.u32 + 66, ctx.r10.u16);
	// lwz r30,132(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
loc_82AB6FB0:
	// cmplwi cr6,r30,0
	cr6.compare<uint32_t>(ctx.r30.u32, 0, xer);
	// stw r28,128(r31)
	REX_STORE_U32(ctx.r31.u32 + 128, ctx.r28.u32);
	// beq cr6,0x82ab6fd4
	if (cr6.eq) goto loc_82AB6FD4;
	// lwz r11,0(r30)
	r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
	// addi r4,r31,136
	ctx.r4.s64 = ctx.r31.s64 + 136;
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// lwz r10,4(r11)
	ctx.r10.u64 = REX_LOAD_U32(r11.u32 + 4);
	// mtctr r10
	ctr.u64 = ctx.r10.u64;
	// bctrl 
	ctx.lr = 0x82AB6FD4;
	ctx.r11 = r11;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
loc_82AB6FD4:
	// lwz r11,68(r25)
	r11.u64 = REX_LOAD_U32(ctx.r25.u32 + 68);
	// addi r29,r29,40
	ctx.r29.s64 = ctx.r29.s64 + 40;
	// cmplw cr6,r29,r11
	cr6.compare<uint32_t>(ctx.r29.u32, r11.u32, xer);
	// bne cr6,0x82ab6f20
	if (!cr6.eq) goto loc_82AB6F20;
loc_82AB6FE4:
	// stw r27,96(r31)
	REX_STORE_U32(ctx.r31.u32 + 96, ctx.r27.u32);
	// stw r27,100(r31)
	REX_STORE_U32(ctx.r31.u32 + 100, ctx.r27.u32);
	// stw r27,104(r31)
	REX_STORE_U32(ctx.r31.u32 + 104, ctx.r27.u32);
	// lwz r10,116(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 116);
	// lwz r11,0(r10)
	r11.u64 = REX_LOAD_U32(ctx.r10.u32 + 0);
	// cmplw cr6,r11,r10
	cr6.compare<uint32_t>(r11.u32, ctx.r10.u32, xer);
	// stw r11,88(r31)
	REX_STORE_U32(ctx.r31.u32 + 88, r11.u32);
	// beq cr6,0x82ab7028
	if (cr6.eq) goto loc_82AB7028;
loc_82AB7004:
	// addi r4,r11,16
	ctx.r4.s64 = r11.s64 + 16;
	// addi r3,r31,96
	ctx.r3.s64 = ctx.r31.s64 + 96;
	// bl 0x82ab6cd8
	ctx.lr = 0x82AB7010;
	__imp__sub_82AB6CD8(ctx, base);
	// addi r3,r31,88
	ctx.r3.s64 = ctx.r31.s64 + 88;
	// bl 0x82ab4740
	ctx.lr = 0x82AB7018;
	__imp__sub_82AB4740(ctx, base);
	// lwz r10,116(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 116);
	// lwz r11,88(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 88);
	// cmplw cr6,r11,r10
	cr6.compare<uint32_t>(r11.u32, ctx.r10.u32, xer);
	// bne cr6,0x82ab7004
	if (!cr6.eq) goto loc_82AB7004;
loc_82AB7028:
	// lwz r11,0(r24)
	r11.u64 = REX_LOAD_U32(ctx.r24.u32 + 0);
	// addi r4,r31,96
	ctx.r4.s64 = ctx.r31.s64 + 96;
	// mr r3,r24
	ctx.r3.u64 = ctx.r24.u64;
	// lwz r10,0(r11)
	ctx.r10.u64 = REX_LOAD_U32(r11.u32 + 0);
	// mtctr r10
	ctr.u64 = ctx.r10.u64;
	// bctrl 
	ctx.lr = 0x82AB7040;
	ctx.r11 = r11;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	// lwz r3,96(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 96);
	// cmplwi cr6,r3,0
	cr6.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq cr6,0x82ab7068
	if (cr6.eq) goto loc_82AB7068;
	// lbz r6,80(r31)
	ctx.r6.u64 = REX_LOAD_U8(ctx.r31.u32 + 80);
	// addi r5,r31,108
	ctx.r5.s64 = ctx.r31.s64 + 108;
	// lwz r4,100(r31)
	ctx.r4.u64 = REX_LOAD_U32(ctx.r31.u32 + 100);
	// stb r6,80(r31)
	REX_STORE_U8(ctx.r31.u32 + 80, ctx.r6.u8);
	// bl 0x82831f50
	ctx.lr = 0x82AB7060;
	__imp__sub_82831F50(ctx, base);
	// lwz r3,96(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 96);
	// bl 0x823fd208
	ctx.lr = 0x82AB7068;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
loc_82AB7068:
	// stw r27,96(r31)
	REX_STORE_U32(ctx.r31.u32 + 96, ctx.r27.u32);
	// stw r27,100(r31)
	REX_STORE_U32(ctx.r31.u32 + 100, ctx.r27.u32);
	// stw r27,104(r31)
	REX_STORE_U32(ctx.r31.u32 + 104, ctx.r27.u32);
	// lwz r6,116(r31)
	ctx.r6.u64 = REX_LOAD_U32(ctx.r31.u32 + 116);
	// addi r4,r31,112
	ctx.r4.s64 = ctx.r31.s64 + 112;
	// addi r3,r31,88
	ctx.r3.s64 = ctx.r31.s64 + 88;
	// stw r6,88(r31)
	REX_STORE_U32(ctx.r31.u32 + 88, ctx.r6.u32);
	// lwz r5,0(r6)
	ctx.r5.u64 = REX_LOAD_U32(ctx.r6.u32 + 0);
	// bl 0x82ab6990
	ctx.lr = 0x82AB708C;
	__imp__sub_82AB6990(ctx, base);
	// lwz r3,116(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 116);
	// bl 0x823fd208
	ctx.lr = 0x82AB7094;
	ctx.r11 = r11;
	__imp__sub_823FD208(ctx, base);
	r11 = ctx.r11;
	// addi r1,r31,400
	ctx.r1.s64 = ctx.r31.s64 + 400;
	// b 0x82a7de48
	ctx.r11 = r11;
	REX_TAIL_CALL(__restgprlr_24);
}

DEFINE_REX_FUNC(sub_82AB74EC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB751C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB97AC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB97E4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB9A04) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AB9A78) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82ABAD88) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AE321C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AE3380) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AEABE8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AEF61C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82AFAAD0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82B3B9E4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82B3B9F8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82B570E8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82B5CC84) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82B708A8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82BA8D78) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82BAE6D8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82BD59A8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C09DC8) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// addi r1,r1,160
	ctx.r1.s64 = ctx.r1.s64 + 160;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C09FAC) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C0BF7C) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// addi r1,r1,144
	ctx.r1.s64 = ctx.r1.s64 + 144;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C0CB48) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	PPCRegister r12{};
	// li r10,0
	ctx.r10.s64 = 0;
	// stw r10,0(r11)
	REX_STORE_U32(r11.u32 + 0, ctx.r10.u32);
	// lwz r3,148(r1)
	ctx.r3.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 148);
	// addi r1,r1,128
	ctx.r1.s64 = ctx.r1.s64 + 128;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C0D5BC) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C0E400) {
	REX_FUNC_PROLOGUE();
	PPCRegister r12{};
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C40DF8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C4C6D0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C519F0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C51A30) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C51A58) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C51A80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C51AA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C5934C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C600D4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C60694) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C76794) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C7C600) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C877C0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82C8B580) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CA10C8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CECF98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CECFE0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CED028) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CED148) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CED190) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CED25C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CED574) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CF5050) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CF50DC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CF6588) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CFDA00) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82CFDA30) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82D46D20) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82D56B60) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82D594E0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82D93648) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DBDCC0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DC3F00) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD33D4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD3408) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD3420) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD3444) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD3468) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DD39A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DDA594) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82DF0494) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E07B04) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E327A4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E3B378) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E4F46C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E4F4D8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B3A8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B3D0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B458) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B480) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B4A8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B4D0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B500) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B530) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B558) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B580) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B5B0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B5D8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B600) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B628) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B658) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B680) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B6B0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B6E0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B710) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B738) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B768) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5B790) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5C4C8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E5D9B8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E61FE0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E6210C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82E6234C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82EC5390) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F037A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F2A270) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F2E0A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F30900) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F3CFA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F3DAE4) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	PPCRegister r12{};
	// lwz r10,1456(r3)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r3.u32 + 1456);
	// stw r10,1412(r11)
	REX_STORE_U32(r11.u32 + 1412, ctx.r10.u32);
	// lwz r9,164(r1)
	ctx.r9.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 164);
	// lwz r8,164(r1)
	ctx.r8.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 164);
	// lwz r7,1460(r9)
	ctx.r7.u64 = REX_LOAD_U32(ctx.r9.u32 + 1460);
	// stw r7,1416(r8)
	REX_STORE_U32(ctx.r8.u32 + 1416, ctx.r7.u32);
	// lwz r6,164(r1)
	ctx.r6.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 164);
	// li r5,0
	ctx.r5.s64 = 0;
	// stw r5,1444(r6)
	REX_STORE_U32(ctx.r6.u32 + 1444, ctx.r5.u32);
	// lwz r4,164(r1)
	ctx.r4.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + 164);
	// li r3,1
	ctx.r3.s64 = 1;
	// stw r3,1388(r4)
	REX_STORE_U32(ctx.r4.u32 + 1388, ctx.r3.u32);
	// addi r1,r1,144
	ctx.r1.s64 = ctx.r1.s64 + 144;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F443B0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F443DC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F8B494) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	// add r10,r11,r6
	ctx.r10.u64 = r11.u64 + ctx.r6.u64;
	// lwz r11,192(r3)
	r11.u64 = REX_LOAD_U32(ctx.r3.u32 + 192);
	// add r9,r6,r11
	ctx.r9.u64 = ctx.r6.u64 + r11.u64;
	// stw r10,80(r3)
	REX_STORE_U32(ctx.r3.u32 + 80, ctx.r10.u32);
	// stw r9,192(r3)
	REX_STORE_U32(ctx.r3.u32 + 192, ctx.r9.u32);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F9A2DC) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_82F9A45C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83007B8C) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	PPCRegister r12{};
	// beq cr6,0x83007bb4
	if (cr6.eq) goto loc_83007BB4;
	// rotlwi r3,r11,0
	ctx.r3.u64 = __builtin_rotateleft32(r11.u32, 0);
	// lwz r11,0(r3)
	r11.u64 = REX_LOAD_U32(ctx.r3.u32 + 0);
	// lwz r10,16(r11)
	ctx.r10.u64 = REX_LOAD_U32(r11.u32 + 16);
	// mtctr r10
	ctr.u64 = ctx.r10.u64;
	// bctrl 
	ctx.lr = 0x83007BA4;
	ctx.r11 = r11; ctx.r12 = r12;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
loc_83007BB4:
	// lwz r3,84(r3)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r3.u32 + 84);
	// lwz r11,0(r3)
	r11.u64 = REX_LOAD_U32(ctx.r3.u32 + 0);
	// lwz r10,16(r11)
	ctx.r10.u64 = REX_LOAD_U32(r11.u32 + 16);
	// mtctr r10
	ctr.u64 = ctx.r10.u64;
	// bctrl 
	ctx.lr = 0x83007BC8;
	ctx.r11 = r11; ctx.r12 = r12;
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83008EC0) {
	REX_FUNC_PROLOGUE();
	PPCRegister ctr{};
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r0{};
	PPCRegister r11{};
	PPCRegister r12{};
	// mtctr r0
	ctr.u64 = r0.u64;
	// bctr 
	switch (ctx.r10.u32) {
	case 0:
		goto loc_83008F10;
	case 1:
		goto loc_83008EF8;
	case 2:
		goto loc_83008EF8;
	case 3:
		goto loc_83008EF8;
	case 4:
		goto loc_83008EF8;
	case 5:
		goto loc_83008EF8;
	case 6:
		goto loc_83008F10;
	case 7:
		goto loc_83008F10;
	case 8:
		goto loc_83008F10;
	case 9:
		goto loc_83008F10;
	case 10:
		goto loc_83008F10;
	case 11:
		goto loc_83008F10;
	default:
		__builtin_trap(); // Switch case out of range
	}
loc_83008EF8:
	// li r3,25
	ctx.r3.s64 = 25;
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
loc_83008F10:
	// cmplwi cr6,r10,11
	cr6.compare<uint32_t>(ctx.r10.u32, 11, xer);
	// bgt cr6,0x83008ef8
	if (cr6.gt) goto loc_83008EF8;
	// lis r12,-31999
	r12.s64 = -2097086464;
	// rlwinm r0,r10,2,0,29
	r0.u64 = ((uint32_t)(ctx.r10.u32 << 2));
	// addi r12,r12,-28880
	r12.s64 = r12.s64 + -28880;
	// lwzx r0,r12,r0
	r0.u64 = REX_LOAD_U32(r12.u32 + r0.u32);
	// mtctr r0
	ctr.u64 = r0.u64;
	// bctr 
	switch (ctx.r10.u32) {
	case 0:
		goto loc_83008F60;
	case 1:
		goto loc_83008FA8;
	case 2:
		goto loc_83008FA8;
	case 3:
		goto loc_83008FA8;
	case 4:
		goto loc_83008FA8;
	case 5:
		goto loc_83008FA8;
	case 6:
		goto loc_83008F60;
	case 7:
		goto loc_83008F60;
	case 8:
		goto loc_83008F60;
	case 9:
		goto loc_83008F60;
	case 10:
		goto loc_83008F60;
	case 11:
		goto loc_83008F60;
	default:
		__builtin_trap(); // Switch case out of range
	}
loc_83008F60:
	// lis r12,-31999
	r12.s64 = -2097086464;
	// rlwinm r0,r10,2,0,29
	r0.u64 = ((uint32_t)(ctx.r10.u32 << 2));
	// addi r12,r12,-28808
	r12.s64 = r12.s64 + -28808;
	// lwzx r0,r12,r0
	r0.u64 = REX_LOAD_U32(r12.u32 + r0.u32);
	// mtctr r0
	ctr.u64 = r0.u64;
	// bctr 
	switch (ctx.r10.u32) {
	case 0:
		goto loc_83008FA8;
	case 1:
		goto loc_83008EF8;
	case 2:
		goto loc_83008EF8;
	case 3:
		goto loc_83008EF8;
	case 4:
		goto loc_83008EF8;
	case 5:
		goto loc_83008EF8;
	case 6:
		goto loc_83008FA8;
	case 7:
		goto loc_83008FA8;
	case 8:
		goto loc_83008FA8;
	case 9:
		goto loc_83008FA8;
	case 10:
		goto loc_83008FA8;
	case 11:
		goto loc_83008FA8;
	default:
		__builtin_trap(); // Switch case out of range
	}
loc_83008FA8:
	// lwz r10,312(r31)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r31.u32 + 312);
	// cmplwi cr6,r10,0
	cr6.compare<uint32_t>(ctx.r10.u32, 0, xer);
	// beq cr6,0x83008fc8
	if (cr6.eq) goto loc_83008FC8;
	// lwz r11,292(r31)
	r11.u64 = REX_LOAD_U32(ctx.r31.u32 + 292);
	// add r3,r11,r10
	ctx.r3.u64 = r11.u64 + ctx.r10.u64;
	// bl 0x823f3138
	ctx.lr = 0x83008FC0;
	sub_823F3138(ctx, base);
	// li r11,0
	r11.s64 = 0;
	// stw r11,312(r31)
	REX_STORE_U32(ctx.r31.u32 + 312, r11.u32);
loc_83008FC8:
	// li r3,0
	ctx.r3.s64 = 0;
	// addi r1,r1,96
	ctx.r1.s64 = ctx.r1.s64 + 96;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830A6FA0) {
	REX_FUNC_PROLOGUE();
	PPCRegister r11{};
	PPCRegister r12{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x830a6fc0
	goto loc_830A6FC0;
loc_830A6FC0:
	// li r11,1
	r11.s64 = 1;
	// li r3,0
	ctx.r3.s64 = 0;
	// stw r11,32(r30)
	REX_STORE_U32(ctx.r30.u32 + 32, r11.u32);
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// lwz r12,-8(r1)
	r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = r12.u64;
	// ld r30,-24(r1)
	ctx.r30.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -24);
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830A6FB0) {
	REX_FUNC_PROLOGUE();
	// lis r3,-32761
	ctx.r3.s64 = -2147024896;
	// ori r3,r3,14
	ctx.r3.u64 = ctx.r3.u64 | 14;
	// lwz r30,132(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// b 0x830a6fcc
	goto loc_830A6FCC;
loc_830A6FCC:
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// lwz r12,-8(r1)
	ctx.r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// ld r30,-24(r1)
	ctx.r30.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -24);
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830A6FD4) {
	REX_FUNC_PROLOGUE();
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// ld r30,-24(r1)
	ctx.r30.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -24);
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830AEE5C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830AEE80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830AEEA8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830B666C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830C48B8) {
	REX_FUNC_PROLOGUE();
	// lis r3,-32768
	ctx.r3.s64 = -2147483648;
	// ori r3,r3,16389
	ctx.r3.u64 = ctx.r3.u64 | 16389;
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// lwz r12,-8(r1)
	ctx.r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// ld r30,-24(r1)
	ctx.r30.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -24);
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830C48D0) {
	REX_FUNC_PROLOGUE();
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830C6CA0) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr0 = ctx.cr0;
	PPCCRRegister cr6 = ctx.cr6;
	PPCRegister r11{};
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x830c6cc0
	goto loc_830C6CC0;
loc_830C6CC0:
	// li r4,0
	ctx.r4.s64 = 0;
	// li r3,0
	ctx.r3.s64 = 0;
	// bl 0x830c6830
	ctx.lr = 0x830C6CCC;
	__imp__sub_830C6830(ctx, base);
	// cmplwi r3,0
	cr0.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// stw r3,20(r30)
	REX_STORE_U32(ctx.r30.u32 + 20, ctx.r3.u32);
	// beq 0x830c6d30
	if (cr0.eq) goto loc_830C6D30;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d30
	if (cr6.eq) goto loc_830C6D30;
	// li r4,0
	ctx.r4.s64 = 0;
	// li r3,0
	ctx.r3.s64 = 0;
	// bl 0x830c6830
	ctx.lr = 0x830C6CEC;
	__imp__sub_830C6830(ctx, base);
	// stw r3,16(r30)
	REX_STORE_U32(ctx.r30.u32 + 16, ctx.r3.u32);
	// cmplwi r3,0
	cr0.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq 0x830c6d30
	if (cr0.eq) goto loc_830C6D30;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d30
	if (cr6.eq) goto loc_830C6D30;
	// li r4,0
	ctx.r4.s64 = 0;
	// li r3,1
	ctx.r3.s64 = 1;
	// bl 0x830c6830
	ctx.lr = 0x830C6D0C;
	__imp__sub_830C6830(ctx, base);
	// stw r3,12(r30)
	REX_STORE_U32(ctx.r30.u32 + 12, ctx.r3.u32);
	// cmplwi r3,0
	cr0.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq 0x830c6d30
	if (cr0.eq) goto loc_830C6D30;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d30
	if (cr6.eq) goto loc_830C6D30;
	// li r28,0
	ctx.r28.s64 = 0;
	// li r11,1
	r11.s64 = 1;
	// stw r11,8(r30)
	REX_STORE_U32(ctx.r30.u32 + 8, r11.u32);
	// b 0x830c6d98
	goto loc_830C6D98;
loc_830C6D30:
	// lis r28,-32761
	ctx.r28.s64 = -2147024896;
	// ori r28,r28,14
	ctx.r28.u64 = ctx.r28.u64 | 14;
	// lwz r3,12(r30)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r30.u32 + 12);
	// cmplwi cr6,r3,0
	cr6.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq cr6,0x830c6d5c
	if (cr6.eq) goto loc_830C6D5C;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d5c
	if (cr6.eq) goto loc_830C6D5C;
	// bl 0x830c6c18
	ctx.lr = 0x830C6D50;
	__imp__sub_830C6C18(ctx, base);
	// li r29,0
	ctx.r29.s64 = 0;
	// stw r29,12(r30)
	REX_STORE_U32(ctx.r30.u32 + 12, ctx.r29.u32);
	// b 0x830c6d60
	goto loc_830C6D60;
loc_830C6D5C:
	// li r29,0
	ctx.r29.s64 = 0;
loc_830C6D60:
	// lwz r3,16(r30)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r30.u32 + 16);
	// cmplwi cr6,r3,0
	cr6.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq cr6,0x830c6d7c
	if (cr6.eq) goto loc_830C6D7C;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d7c
	if (cr6.eq) goto loc_830C6D7C;
	// bl 0x830c6c18
	ctx.lr = 0x830C6D78;
	__imp__sub_830C6C18(ctx, base);
	// stw r29,16(r30)
	REX_STORE_U32(ctx.r30.u32 + 16, ctx.r29.u32);
loc_830C6D7C:
	// lwz r3,20(r30)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r30.u32 + 20);
	// cmplwi cr6,r3,0
	cr6.compare<uint32_t>(ctx.r3.u32, 0, xer);
	// beq cr6,0x830c6d98
	if (cr6.eq) goto loc_830C6D98;
	// cmpwi cr6,r3,-1
	cr6.compare<int32_t>(ctx.r3.s32, -1, xer);
	// beq cr6,0x830c6d98
	if (cr6.eq) goto loc_830C6D98;
	// bl 0x830c6c18
	ctx.lr = 0x830C6D94;
	__imp__sub_830C6C18(ctx, base);
	// stw r29,20(r30)
	REX_STORE_U32(ctx.r30.u32 + 20, ctx.r29.u32);
loc_830C6D98:
	// mr r3,r28
	ctx.r3.u64 = ctx.r28.u64;
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// b 0x82a7de58
	ctx.r11 = r11;
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_830C6CB0) {
	REX_FUNC_PROLOGUE();
	// lis r3,-32761
	ctx.r3.s64 = -2147024896;
	// ori r3,r3,14
	ctx.r3.u64 = ctx.r3.u64 | 14;
	// lwz r30,148(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 148);
	// b 0x830c6d9c
	goto loc_830C6D9C;
loc_830C6D9C:
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_830E1008) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830E2160) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830E2190) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830F80F8) {
	REX_FUNC_PROLOGUE();
	// bl 0x82a8c588
	ctx.lr = 0x830F80FC;
	__imp__sub_82A8C588(ctx, base);
	// addi r1,r31,96
	ctx.r1.s64 = ctx.r31.s64 + 96;
	// lwz r12,-8(r1)
	ctx.r12.u64 = REX_STACK_LOAD_U32(ctx.r1.u32 + -8);
	// mtlr r12
	ctx.lr = ctx.r12.u64;
	// ld r31,-16(r1)
	ctx.r31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -16);
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830F810C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830F8464) {
	REX_FUNC_PROLOGUE();
	// bl 0x82a8c588
	ctx.lr = 0x830F8468;
	__imp__sub_82A8C588(ctx, base);
	// lwz r3,92(r31)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r31.u32 + 92);
	// b 0x830f8474
	goto loc_830F8474;
loc_830F8474:
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_830F85A4) {
	REX_FUNC_PROLOGUE();
	// bl 0x82a8c588
	ctx.lr = 0x830F85A8;
	__imp__sub_82A8C588(ctx, base);
	// addi r1,r31,128
	ctx.r1.s64 = ctx.r31.s64 + 128;
	// b 0x82a7de58
	REX_TAIL_CALL(__restgprlr_28);
}

DEFINE_REX_FUNC(sub_830F8C84) {
	REX_FUNC_PROLOGUE();
	// bl 0x82a8c588
	ctx.lr = 0x830F8C88;
	__imp__sub_82A8C588(ctx, base);
	// lwz r29,80(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 80);
	// lwz r30,84(r31)
	ctx.r30.u64 = REX_LOAD_U32(ctx.r31.u32 + 84);
	// li r11,0
	ctx.r11.s64 = 0;
	// stw r11,0(r30)
	REX_STORE_U32(ctx.r30.u32 + 0, ctx.r11.u32);
	// li r11,0
	ctx.r11.s64 = 0;
	// stw r11,8(r29)
	REX_STORE_U32(ctx.r29.u32 + 8, ctx.r11.u32);
	// b 0x830f8d34
	goto loc_830F8D34;
loc_830F8D34:
	// li r3,1
	ctx.r3.s64 = 1;
	// addi r1,r31,144
	ctx.r1.s64 = ctx.r31.s64 + 144;
	// b 0x82a7de54
	REX_TAIL_CALL(__restgprlr_27);
}

DEFINE_REX_FUNC(sub_830FDE80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FDF20) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FDF98) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FE010) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FE088) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FE100) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FE894) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_830FEC80) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83100484) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831005D0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83100994) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83100BE8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8310221C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831022A8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83102320) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8310241C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83106C24) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8312F6DC) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x8312f6f4
	goto loc_8312F6F4;
loc_8312F6F4:
	// nop 
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// beq cr6,0x8312f710
	if (cr6.eq) goto loc_8312F710;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ece6c
	ctx.lr = 0x8312F710;
	__imp__RtlEnterCriticalSection(ctx, base);
loc_8312F710:
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x8312f728
	goto loc_8312F728;
loc_8312F728:
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// beq cr6,0x8312f738
	if (cr6.eq) goto loc_8312F738;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ece7c
	ctx.lr = 0x8312F738;
	__imp__RtlLeaveCriticalSection(ctx, base);
loc_8312F738:
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// b 0x82a7de5c
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_8312F6EC) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	// li r30,0
	ctx.r30.s64 = 0;
	// lwz r29,132(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// nop 
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// beq cr6,0x8312f710
	if (cr6.eq) goto loc_8312F710;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ece6c
	ctx.lr = 0x8312F710;
	__imp__RtlEnterCriticalSection(ctx, base);
loc_8312F710:
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// mr r8,r8
	ctx.r8.u64 = ctx.r8.u64;
	// b 0x8312f728
	goto loc_8312F728;
loc_8312F728:
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// beq cr6,0x8312f738
	if (cr6.eq) goto loc_8312F738;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ece7c
	ctx.lr = 0x8312F738;
	__imp__RtlLeaveCriticalSection(ctx, base);
loc_8312F738:
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// b 0x82a7de5c
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_8312F720) {
	REX_FUNC_PROLOGUE();
	PPCXERRegister xer{};
	PPCCRRegister cr6 = ctx.cr6;
	// li r30,0
	ctx.r30.s64 = 0;
	// lwz r29,132(r31)
	ctx.r29.u64 = REX_LOAD_U32(ctx.r31.u32 + 132);
	// cmpwi cr6,r30,0
	cr6.compare<int32_t>(ctx.r30.s32, 0, xer);
	// beq cr6,0x8312f738
	if (cr6.eq) goto loc_8312F738;
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// bl 0x831ece7c
	ctx.lr = 0x8312F738;
	__imp__RtlLeaveCriticalSection(ctx, base);
loc_8312F738:
	// mr r3,r30
	ctx.r3.u64 = ctx.r30.u64;
	// addi r1,r31,112
	ctx.r1.s64 = ctx.r31.s64 + 112;
	// b 0x82a7de5c
	REX_TAIL_CALL(__restgprlr_29);
}

DEFINE_REX_FUNC(sub_8314D2D8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314D350) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314D3C8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314D440) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314D4B8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314D5B8) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314DF78) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314E150) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314EDA0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_8314F084) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831502A0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83150E28) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83150EC0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83150F58) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83152A64) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831539B0) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_83156334) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831E79A4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831E7AF4) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

DEFINE_REX_FUNC(sub_831ECD3C) {
	REX_FUNC_PROLOGUE();
	// blr 
	return;
}

namespace fh1nx {

void RegisterOrphanFunctions(rex::runtime::FunctionDispatcher* dispatcher) {
  if (!dispatcher) return;
  uint32_t registered = 0;
  if (dispatcher->SetFunction(0x823E494Cu, sub_823E494C)) ++registered;
  if (dispatcher->SetFunction(0x823E8C58u, sub_823E8C58)) ++registered;
  if (dispatcher->SetFunction(0x823E9C0Cu, sub_823E9C0C)) ++registered;
  if (dispatcher->SetFunction(0x823E9C38u, sub_823E9C38)) ++registered;
  if (dispatcher->SetFunction(0x823EF7E4u, sub_823EF7E4)) ++registered;
  if (dispatcher->SetFunction(0x82408400u, sub_82408400)) ++registered;
  if (dispatcher->SetFunction(0x8240AAE4u, sub_8240AAE4)) ++registered;
  if (dispatcher->SetFunction(0x82450B50u, sub_82450B50)) ++registered;
  if (dispatcher->SetFunction(0x8245BEE4u, sub_8245BEE4)) ++registered;
  if (dispatcher->SetFunction(0x8246E970u, sub_8246E970)) ++registered;
  if (dispatcher->SetFunction(0x82470580u, sub_82470580)) ++registered;
  if (dispatcher->SetFunction(0x82474D0Cu, sub_82474D0C)) ++registered;
  if (dispatcher->SetFunction(0x8249E5DCu, sub_8249E5DC)) ++registered;
  if (dispatcher->SetFunction(0x8249EA4Cu, sub_8249EA4C)) ++registered;
  if (dispatcher->SetFunction(0x824A2A74u, sub_824A2A74)) ++registered;
  if (dispatcher->SetFunction(0x824A2AFCu, sub_824A2AFC)) ++registered;
  if (dispatcher->SetFunction(0x824A2B1Cu, sub_824A2B1C)) ++registered;
  if (dispatcher->SetFunction(0x824A2B3Cu, sub_824A2B3C)) ++registered;
  if (dispatcher->SetFunction(0x824A2B5Cu, sub_824A2B5C)) ++registered;
  if (dispatcher->SetFunction(0x824A2B80u, sub_824A2B80)) ++registered;
  if (dispatcher->SetFunction(0x824A2BA8u, sub_824A2BA8)) ++registered;
  if (dispatcher->SetFunction(0x824A2BD0u, sub_824A2BD0)) ++registered;
  if (dispatcher->SetFunction(0x824A2C58u, sub_824A2C58)) ++registered;
  if (dispatcher->SetFunction(0x824A2C80u, sub_824A2C80)) ++registered;
  if (dispatcher->SetFunction(0x824A2CA8u, sub_824A2CA8)) ++registered;
  if (dispatcher->SetFunction(0x824A2CD0u, sub_824A2CD0)) ++registered;
  if (dispatcher->SetFunction(0x824A2CF8u, sub_824A2CF8)) ++registered;
  if (dispatcher->SetFunction(0x824A2D20u, sub_824A2D20)) ++registered;
  if (dispatcher->SetFunction(0x824A2D4Cu, sub_824A2D4C)) ++registered;
  if (dispatcher->SetFunction(0x824A2D6Cu, sub_824A2D6C)) ++registered;
  if (dispatcher->SetFunction(0x824A2DD0u, sub_824A2DD0)) ++registered;
  if (dispatcher->SetFunction(0x824A2DF4u, sub_824A2DF4)) ++registered;
  if (dispatcher->SetFunction(0x824A2E14u, sub_824A2E14)) ++registered;
  if (dispatcher->SetFunction(0x824A2E34u, sub_824A2E34)) ++registered;
  if (dispatcher->SetFunction(0x824A2E54u, sub_824A2E54)) ++registered;
  if (dispatcher->SetFunction(0x824A2E74u, sub_824A2E74)) ++registered;
  if (dispatcher->SetFunction(0x824A2E94u, sub_824A2E94)) ++registered;
  if (dispatcher->SetFunction(0x824A2EB4u, sub_824A2EB4)) ++registered;
  if (dispatcher->SetFunction(0x824A2ED4u, sub_824A2ED4)) ++registered;
  if (dispatcher->SetFunction(0x824A2EF4u, sub_824A2EF4)) ++registered;
  if (dispatcher->SetFunction(0x824A2F14u, sub_824A2F14)) ++registered;
  if (dispatcher->SetFunction(0x824A2F34u, sub_824A2F34)) ++registered;
  if (dispatcher->SetFunction(0x824A2F60u, sub_824A2F60)) ++registered;
  if (dispatcher->SetFunction(0x824A2F84u, sub_824A2F84)) ++registered;
  if (dispatcher->SetFunction(0x824A2FA4u, sub_824A2FA4)) ++registered;
  if (dispatcher->SetFunction(0x824A2FC4u, sub_824A2FC4)) ++registered;
  if (dispatcher->SetFunction(0x824A2FE4u, sub_824A2FE4)) ++registered;
  if (dispatcher->SetFunction(0x824A3004u, sub_824A3004)) ++registered;
  if (dispatcher->SetFunction(0x824A3024u, sub_824A3024)) ++registered;
  if (dispatcher->SetFunction(0x824A3044u, sub_824A3044)) ++registered;
  if (dispatcher->SetFunction(0x824A3064u, sub_824A3064)) ++registered;
  if (dispatcher->SetFunction(0x824A3088u, sub_824A3088)) ++registered;
  if (dispatcher->SetFunction(0x824A31D8u, sub_824A31D8)) ++registered;
  if (dispatcher->SetFunction(0x824A3904u, sub_824A3904)) ++registered;
  if (dispatcher->SetFunction(0x824A5988u, sub_824A5988)) ++registered;
  if (dispatcher->SetFunction(0x824A6D60u, sub_824A6D60)) ++registered;
  if (dispatcher->SetFunction(0x824A72F8u, sub_824A72F8)) ++registered;
  if (dispatcher->SetFunction(0x824E55ACu, sub_824E55AC)) ++registered;
  if (dispatcher->SetFunction(0x824E761Cu, sub_824E761C)) ++registered;
  if (dispatcher->SetFunction(0x824E9CDCu, sub_824E9CDC)) ++registered;
  if (dispatcher->SetFunction(0x824EB270u, sub_824EB270)) ++registered;
  if (dispatcher->SetFunction(0x8252FD48u, sub_8252FD48)) ++registered;
  if (dispatcher->SetFunction(0x82559F28u, sub_82559F28)) ++registered;
  if (dispatcher->SetFunction(0x82589608u, sub_82589608)) ++registered;
  if (dispatcher->SetFunction(0x8258A154u, sub_8258A154)) ++registered;
  if (dispatcher->SetFunction(0x825C7E14u, sub_825C7E14)) ++registered;
  if (dispatcher->SetFunction(0x825C7E40u, sub_825C7E40)) ++registered;
  if (dispatcher->SetFunction(0x825D5E98u, sub_825D5E98)) ++registered;
  if (dispatcher->SetFunction(0x825F48E8u, sub_825F48E8)) ++registered;
  if (dispatcher->SetFunction(0x82611B7Cu, sub_82611B7C)) ++registered;
  if (dispatcher->SetFunction(0x82615588u, sub_82615588)) ++registered;
  if (dispatcher->SetFunction(0x82629AB8u, sub_82629AB8)) ++registered;
  if (dispatcher->SetFunction(0x82642914u, sub_82642914)) ++registered;
  if (dispatcher->SetFunction(0x82646F74u, sub_82646F74)) ++registered;
  if (dispatcher->SetFunction(0x8264817Cu, sub_8264817C)) ++registered;
  if (dispatcher->SetFunction(0x8266B230u, sub_8266B230)) ++registered;
  if (dispatcher->SetFunction(0x8267181Cu, sub_8267181C)) ++registered;
  if (dispatcher->SetFunction(0x82677B80u, sub_82677B80)) ++registered;
  if (dispatcher->SetFunction(0x8269B640u, sub_8269B640)) ++registered;
  if (dispatcher->SetFunction(0x8269B660u, sub_8269B660)) ++registered;
  if (dispatcher->SetFunction(0x8269C588u, sub_8269C588)) ++registered;
  if (dispatcher->SetFunction(0x8269C5C0u, sub_8269C5C0)) ++registered;
  if (dispatcher->SetFunction(0x8269E6E8u, sub_8269E6E8)) ++registered;
  if (dispatcher->SetFunction(0x826DB890u, sub_826DB890)) ++registered;
  if (dispatcher->SetFunction(0x826E0DA8u, sub_826E0DA8)) ++registered;
  if (dispatcher->SetFunction(0x8271B268u, sub_8271B268)) ++registered;
  if (dispatcher->SetFunction(0x8272752Cu, sub_8272752C)) ++registered;
  if (dispatcher->SetFunction(0x82762EC4u, sub_82762EC4)) ++registered;
  if (dispatcher->SetFunction(0x82763C10u, sub_82763C10)) ++registered;
  if (dispatcher->SetFunction(0x82763F28u, sub_82763F28)) ++registered;
  if (dispatcher->SetFunction(0x827A87E8u, sub_827A87E8)) ++registered;
  if (dispatcher->SetFunction(0x827A87F8u, sub_827A87F8)) ++registered;
  if (dispatcher->SetFunction(0x827D6118u, sub_827D6118)) ++registered;
  if (dispatcher->SetFunction(0x827DE770u, sub_827DE770)) ++registered;
  if (dispatcher->SetFunction(0x827E8B28u, sub_827E8B28)) ++registered;
  if (dispatcher->SetFunction(0x827E8E3Cu, sub_827E8E3C)) ++registered;
  if (dispatcher->SetFunction(0x827EA910u, sub_827EA910)) ++registered;
  if (dispatcher->SetFunction(0x828081ACu, sub_828081AC)) ++registered;
  if (dispatcher->SetFunction(0x828081D4u, sub_828081D4)) ++registered;
  if (dispatcher->SetFunction(0x828082BCu, sub_828082BC)) ++registered;
  if (dispatcher->SetFunction(0x828082E4u, sub_828082E4)) ++registered;
  if (dispatcher->SetFunction(0x8280858Cu, sub_8280858C)) ++registered;
  if (dispatcher->SetFunction(0x82826650u, sub_82826650)) ++registered;
  if (dispatcher->SetFunction(0x828270A0u, sub_828270A0)) ++registered;
  if (dispatcher->SetFunction(0x82827154u, sub_82827154)) ++registered;
  if (dispatcher->SetFunction(0x82827188u, sub_82827188)) ++registered;
  if (dispatcher->SetFunction(0x82827B6Cu, sub_82827B6C)) ++registered;
  if (dispatcher->SetFunction(0x8282DC20u, sub_8282DC20)) ++registered;
  if (dispatcher->SetFunction(0x8284EF84u, sub_8284EF84)) ++registered;
  if (dispatcher->SetFunction(0x8284EFE8u, sub_8284EFE8)) ++registered;
  if (dispatcher->SetFunction(0x8284F010u, sub_8284F010)) ++registered;
  if (dispatcher->SetFunction(0x8284F038u, sub_8284F038)) ++registered;
  if (dispatcher->SetFunction(0x82855C84u, sub_82855C84)) ++registered;
  if (dispatcher->SetFunction(0x82855CD8u, sub_82855CD8)) ++registered;
  if (dispatcher->SetFunction(0x82865CB0u, sub_82865CB0)) ++registered;
  if (dispatcher->SetFunction(0x82865D48u, sub_82865D48)) ++registered;
  if (dispatcher->SetFunction(0x82865FD0u, sub_82865FD0)) ++registered;
  if (dispatcher->SetFunction(0x8286D4C8u, sub_8286D4C8)) ++registered;
  if (dispatcher->SetFunction(0x8286D69Cu, sub_8286D69C)) ++registered;
  if (dispatcher->SetFunction(0x828818C8u, sub_828818C8)) ++registered;
  if (dispatcher->SetFunction(0x82882A24u, sub_82882A24)) ++registered;
  if (dispatcher->SetFunction(0x82883134u, sub_82883134)) ++registered;
  if (dispatcher->SetFunction(0x82887CECu, sub_82887CEC)) ++registered;
  if (dispatcher->SetFunction(0x82887D4Cu, sub_82887D4C)) ++registered;
  if (dispatcher->SetFunction(0x82887DACu, sub_82887DAC)) ++registered;
  if (dispatcher->SetFunction(0x82887E0Cu, sub_82887E0C)) ++registered;
  if (dispatcher->SetFunction(0x82887E6Cu, sub_82887E6C)) ++registered;
  if (dispatcher->SetFunction(0x828B190Cu, sub_828B190C)) ++registered;
  if (dispatcher->SetFunction(0x828C7B98u, sub_828C7B98)) ++registered;
  if (dispatcher->SetFunction(0x828C9944u, sub_828C9944)) ++registered;
  if (dispatcher->SetFunction(0x828CA928u, sub_828CA928)) ++registered;
  if (dispatcher->SetFunction(0x828E35ACu, sub_828E35AC)) ++registered;
  if (dispatcher->SetFunction(0x8299263Cu, sub_8299263C)) ++registered;
  if (dispatcher->SetFunction(0x82999EBCu, sub_82999EBC)) ++registered;
  if (dispatcher->SetFunction(0x82999EF8u, sub_82999EF8)) ++registered;
  if (dispatcher->SetFunction(0x829A7C6Cu, sub_829A7C6C)) ++registered;
  if (dispatcher->SetFunction(0x829A8534u, sub_829A8534)) ++registered;
  if (dispatcher->SetFunction(0x829C3B08u, sub_829C3B08)) ++registered;
  if (dispatcher->SetFunction(0x829C3B28u, sub_829C3B28)) ++registered;
  if (dispatcher->SetFunction(0x829FC8A4u, sub_829FC8A4)) ++registered;
  if (dispatcher->SetFunction(0x82A1A91Cu, sub_82A1A91C)) ++registered;
  if (dispatcher->SetFunction(0x82A1F3A4u, sub_82A1F3A4)) ++registered;
  if (dispatcher->SetFunction(0x82A447A8u, sub_82A447A8)) ++registered;
  if (dispatcher->SetFunction(0x82A447B8u, sub_82A447B8)) ++registered;
  if (dispatcher->SetFunction(0x82A6FD68u, sub_82A6FD68)) ++registered;
  if (dispatcher->SetFunction(0x82A71890u, sub_82A71890)) ++registered;
  if (dispatcher->SetFunction(0x82A72474u, sub_82A72474)) ++registered;
  if (dispatcher->SetFunction(0x82A725ECu, sub_82A725EC)) ++registered;
  if (dispatcher->SetFunction(0x82A7D458u, sub_82A7D458)) ++registered;
  if (dispatcher->SetFunction(0x82A8B9E4u, sub_82A8B9E4)) ++registered;
  if (dispatcher->SetFunction(0x82A8CEECu, sub_82A8CEEC)) ++registered;
  if (dispatcher->SetFunction(0x82A92BF8u, sub_82A92BF8)) ++registered;
  if (dispatcher->SetFunction(0x82A93644u, sub_82A93644)) ++registered;
  if (dispatcher->SetFunction(0x82A95C78u, sub_82A95C78)) ++registered;
  if (dispatcher->SetFunction(0x82A95CF0u, sub_82A95CF0)) ++registered;
  if (dispatcher->SetFunction(0x82A95D68u, sub_82A95D68)) ++registered;
  if (dispatcher->SetFunction(0x82A9611Cu, sub_82A9611C)) ++registered;
  if (dispatcher->SetFunction(0x82A96414u, sub_82A96414)) ++registered;
  if (dispatcher->SetFunction(0x82A96A48u, sub_82A96A48)) ++registered;
  if (dispatcher->SetFunction(0x82A96C68u, sub_82A96C68)) ++registered;
  if (dispatcher->SetFunction(0x82A96E20u, sub_82A96E20)) ++registered;
  if (dispatcher->SetFunction(0x82A96E98u, sub_82A96E98)) ++registered;
  if (dispatcher->SetFunction(0x82A98470u, sub_82A98470)) ++registered;
  if (dispatcher->SetFunction(0x82A9893Cu, sub_82A9893C)) ++registered;
  if (dispatcher->SetFunction(0x82A98B88u, sub_82A98B88)) ++registered;
  if (dispatcher->SetFunction(0x82A99634u, sub_82A99634)) ++registered;
  if (dispatcher->SetFunction(0x82A99714u, sub_82A99714)) ++registered;
  if (dispatcher->SetFunction(0x82A9E608u, sub_82A9E608)) ++registered;
  if (dispatcher->SetFunction(0x82A9EB00u, sub_82A9EB00)) ++registered;
  if (dispatcher->SetFunction(0x82A9FE78u, sub_82A9FE78)) ++registered;
  if (dispatcher->SetFunction(0x82AA2A50u, sub_82AA2A50)) ++registered;
  if (dispatcher->SetFunction(0x82AA2C38u, sub_82AA2C38)) ++registered;
  if (dispatcher->SetFunction(0x82AA2F94u, sub_82AA2F94)) ++registered;
  if (dispatcher->SetFunction(0x82AA3054u, sub_82AA3054)) ++registered;
  if (dispatcher->SetFunction(0x82AA3550u, sub_82AA3550)) ++registered;
  if (dispatcher->SetFunction(0x82AA35A0u, sub_82AA35A0)) ++registered;
  if (dispatcher->SetFunction(0x82AA9B98u, sub_82AA9B98)) ++registered;
  if (dispatcher->SetFunction(0x82AAAF84u, sub_82AAAF84)) ++registered;
  if (dispatcher->SetFunction(0x82AAB078u, sub_82AAB078)) ++registered;
  if (dispatcher->SetFunction(0x82AAB2ECu, sub_82AAB2EC)) ++registered;
  if (dispatcher->SetFunction(0x82AAC32Cu, sub_82AAC32C)) ++registered;
  if (dispatcher->SetFunction(0x82AAC3ECu, sub_82AAC3EC)) ++registered;
  if (dispatcher->SetFunction(0x82AAC9E8u, sub_82AAC9E8)) ++registered;
  if (dispatcher->SetFunction(0x82AADB8Cu, sub_82AADB8C)) ++registered;
  if (dispatcher->SetFunction(0x82AADBB4u, sub_82AADBB4)) ++registered;
  if (dispatcher->SetFunction(0x82AAFD58u, sub_82AAFD58)) ++registered;
  if (dispatcher->SetFunction(0x82AAFD7Cu, sub_82AAFD7C)) ++registered;
  if (dispatcher->SetFunction(0x82AB0C60u, sub_82AB0C60)) ++registered;
  if (dispatcher->SetFunction(0x82AB341Cu, sub_82AB341C)) ++registered;
  if (dispatcher->SetFunction(0x82AB3AA0u, sub_82AB3AA0)) ++registered;
  if (dispatcher->SetFunction(0x82AB40B8u, sub_82AB40B8)) ++registered;
  if (dispatcher->SetFunction(0x82AB415Cu, sub_82AB415C)) ++registered;
  if (dispatcher->SetFunction(0x82AB4588u, sub_82AB4588)) ++registered;
  if (dispatcher->SetFunction(0x82AB4660u, sub_82AB4660)) ++registered;
  if (dispatcher->SetFunction(0x82AB5660u, sub_82AB5660)) ++registered;
  if (dispatcher->SetFunction(0x82AB6E00u, sub_82AB6E00)) ++registered;
  if (dispatcher->SetFunction(0x82AB74ECu, sub_82AB74EC)) ++registered;
  if (dispatcher->SetFunction(0x82AB751Cu, sub_82AB751C)) ++registered;
  if (dispatcher->SetFunction(0x82AB97ACu, sub_82AB97AC)) ++registered;
  if (dispatcher->SetFunction(0x82AB97E4u, sub_82AB97E4)) ++registered;
  if (dispatcher->SetFunction(0x82AB9A04u, sub_82AB9A04)) ++registered;
  if (dispatcher->SetFunction(0x82AB9A78u, sub_82AB9A78)) ++registered;
  if (dispatcher->SetFunction(0x82ABAD88u, sub_82ABAD88)) ++registered;
  if (dispatcher->SetFunction(0x82AE321Cu, sub_82AE321C)) ++registered;
  if (dispatcher->SetFunction(0x82AE3380u, sub_82AE3380)) ++registered;
  if (dispatcher->SetFunction(0x82AEABE8u, sub_82AEABE8)) ++registered;
  if (dispatcher->SetFunction(0x82AEF61Cu, sub_82AEF61C)) ++registered;
  if (dispatcher->SetFunction(0x82AFAAD0u, sub_82AFAAD0)) ++registered;
  if (dispatcher->SetFunction(0x82B3B9E4u, sub_82B3B9E4)) ++registered;
  if (dispatcher->SetFunction(0x82B3B9F8u, sub_82B3B9F8)) ++registered;
  if (dispatcher->SetFunction(0x82B570E8u, sub_82B570E8)) ++registered;
  if (dispatcher->SetFunction(0x82B5CC84u, sub_82B5CC84)) ++registered;
  if (dispatcher->SetFunction(0x82B708A8u, sub_82B708A8)) ++registered;
  if (dispatcher->SetFunction(0x82BA8D78u, sub_82BA8D78)) ++registered;
  if (dispatcher->SetFunction(0x82BAE6D8u, sub_82BAE6D8)) ++registered;
  if (dispatcher->SetFunction(0x82BD59A8u, sub_82BD59A8)) ++registered;
  if (dispatcher->SetFunction(0x82C09DC8u, sub_82C09DC8)) ++registered;
  if (dispatcher->SetFunction(0x82C09FACu, sub_82C09FAC)) ++registered;
  if (dispatcher->SetFunction(0x82C0BF7Cu, sub_82C0BF7C)) ++registered;
  if (dispatcher->SetFunction(0x82C0CB48u, sub_82C0CB48)) ++registered;
  if (dispatcher->SetFunction(0x82C0D5BCu, sub_82C0D5BC)) ++registered;
  if (dispatcher->SetFunction(0x82C0E400u, sub_82C0E400)) ++registered;
  if (dispatcher->SetFunction(0x82C40DF8u, sub_82C40DF8)) ++registered;
  if (dispatcher->SetFunction(0x82C4C6D0u, sub_82C4C6D0)) ++registered;
  if (dispatcher->SetFunction(0x82C519F0u, sub_82C519F0)) ++registered;
  if (dispatcher->SetFunction(0x82C51A30u, sub_82C51A30)) ++registered;
  if (dispatcher->SetFunction(0x82C51A58u, sub_82C51A58)) ++registered;
  if (dispatcher->SetFunction(0x82C51A80u, sub_82C51A80)) ++registered;
  if (dispatcher->SetFunction(0x82C51AA8u, sub_82C51AA8)) ++registered;
  if (dispatcher->SetFunction(0x82C5934Cu, sub_82C5934C)) ++registered;
  if (dispatcher->SetFunction(0x82C600D4u, sub_82C600D4)) ++registered;
  if (dispatcher->SetFunction(0x82C60694u, sub_82C60694)) ++registered;
  if (dispatcher->SetFunction(0x82C76794u, sub_82C76794)) ++registered;
  if (dispatcher->SetFunction(0x82C7C600u, sub_82C7C600)) ++registered;
  if (dispatcher->SetFunction(0x82C877C0u, sub_82C877C0)) ++registered;
  if (dispatcher->SetFunction(0x82C8B580u, sub_82C8B580)) ++registered;
  if (dispatcher->SetFunction(0x82CA10C8u, sub_82CA10C8)) ++registered;
  if (dispatcher->SetFunction(0x82CECF98u, sub_82CECF98)) ++registered;
  if (dispatcher->SetFunction(0x82CECFE0u, sub_82CECFE0)) ++registered;
  if (dispatcher->SetFunction(0x82CED028u, sub_82CED028)) ++registered;
  if (dispatcher->SetFunction(0x82CED148u, sub_82CED148)) ++registered;
  if (dispatcher->SetFunction(0x82CED190u, sub_82CED190)) ++registered;
  if (dispatcher->SetFunction(0x82CED25Cu, sub_82CED25C)) ++registered;
  if (dispatcher->SetFunction(0x82CED574u, sub_82CED574)) ++registered;
  if (dispatcher->SetFunction(0x82CF5050u, sub_82CF5050)) ++registered;
  if (dispatcher->SetFunction(0x82CF50DCu, sub_82CF50DC)) ++registered;
  if (dispatcher->SetFunction(0x82CF6588u, sub_82CF6588)) ++registered;
  if (dispatcher->SetFunction(0x82CFDA00u, sub_82CFDA00)) ++registered;
  if (dispatcher->SetFunction(0x82CFDA30u, sub_82CFDA30)) ++registered;
  if (dispatcher->SetFunction(0x82D46D20u, sub_82D46D20)) ++registered;
  if (dispatcher->SetFunction(0x82D56B60u, sub_82D56B60)) ++registered;
  if (dispatcher->SetFunction(0x82D594E0u, sub_82D594E0)) ++registered;
  if (dispatcher->SetFunction(0x82D93648u, sub_82D93648)) ++registered;
  if (dispatcher->SetFunction(0x82DBDCC0u, sub_82DBDCC0)) ++registered;
  if (dispatcher->SetFunction(0x82DC3F00u, sub_82DC3F00)) ++registered;
  if (dispatcher->SetFunction(0x82DD33D4u, sub_82DD33D4)) ++registered;
  if (dispatcher->SetFunction(0x82DD3408u, sub_82DD3408)) ++registered;
  if (dispatcher->SetFunction(0x82DD3420u, sub_82DD3420)) ++registered;
  if (dispatcher->SetFunction(0x82DD3444u, sub_82DD3444)) ++registered;
  if (dispatcher->SetFunction(0x82DD3468u, sub_82DD3468)) ++registered;
  if (dispatcher->SetFunction(0x82DD39A0u, sub_82DD39A0)) ++registered;
  if (dispatcher->SetFunction(0x82DDA594u, sub_82DDA594)) ++registered;
  if (dispatcher->SetFunction(0x82DF0494u, sub_82DF0494)) ++registered;
  if (dispatcher->SetFunction(0x82E07B04u, sub_82E07B04)) ++registered;
  if (dispatcher->SetFunction(0x82E327A4u, sub_82E327A4)) ++registered;
  if (dispatcher->SetFunction(0x82E3B378u, sub_82E3B378)) ++registered;
  if (dispatcher->SetFunction(0x82E4F46Cu, sub_82E4F46C)) ++registered;
  if (dispatcher->SetFunction(0x82E4F4D8u, sub_82E4F4D8)) ++registered;
  if (dispatcher->SetFunction(0x82E5B3A8u, sub_82E5B3A8)) ++registered;
  if (dispatcher->SetFunction(0x82E5B3D0u, sub_82E5B3D0)) ++registered;
  if (dispatcher->SetFunction(0x82E5B458u, sub_82E5B458)) ++registered;
  if (dispatcher->SetFunction(0x82E5B480u, sub_82E5B480)) ++registered;
  if (dispatcher->SetFunction(0x82E5B4A8u, sub_82E5B4A8)) ++registered;
  if (dispatcher->SetFunction(0x82E5B4D0u, sub_82E5B4D0)) ++registered;
  if (dispatcher->SetFunction(0x82E5B500u, sub_82E5B500)) ++registered;
  if (dispatcher->SetFunction(0x82E5B530u, sub_82E5B530)) ++registered;
  if (dispatcher->SetFunction(0x82E5B558u, sub_82E5B558)) ++registered;
  if (dispatcher->SetFunction(0x82E5B580u, sub_82E5B580)) ++registered;
  if (dispatcher->SetFunction(0x82E5B5B0u, sub_82E5B5B0)) ++registered;
  if (dispatcher->SetFunction(0x82E5B5D8u, sub_82E5B5D8)) ++registered;
  if (dispatcher->SetFunction(0x82E5B600u, sub_82E5B600)) ++registered;
  if (dispatcher->SetFunction(0x82E5B628u, sub_82E5B628)) ++registered;
  if (dispatcher->SetFunction(0x82E5B658u, sub_82E5B658)) ++registered;
  if (dispatcher->SetFunction(0x82E5B680u, sub_82E5B680)) ++registered;
  if (dispatcher->SetFunction(0x82E5B6B0u, sub_82E5B6B0)) ++registered;
  if (dispatcher->SetFunction(0x82E5B6E0u, sub_82E5B6E0)) ++registered;
  if (dispatcher->SetFunction(0x82E5B710u, sub_82E5B710)) ++registered;
  if (dispatcher->SetFunction(0x82E5B738u, sub_82E5B738)) ++registered;
  if (dispatcher->SetFunction(0x82E5B768u, sub_82E5B768)) ++registered;
  if (dispatcher->SetFunction(0x82E5B790u, sub_82E5B790)) ++registered;
  if (dispatcher->SetFunction(0x82E5C4C8u, sub_82E5C4C8)) ++registered;
  if (dispatcher->SetFunction(0x82E5D9B8u, sub_82E5D9B8)) ++registered;
  if (dispatcher->SetFunction(0x82E61FE0u, sub_82E61FE0)) ++registered;
  if (dispatcher->SetFunction(0x82E6210Cu, sub_82E6210C)) ++registered;
  if (dispatcher->SetFunction(0x82E6234Cu, sub_82E6234C)) ++registered;
  if (dispatcher->SetFunction(0x82EC5390u, sub_82EC5390)) ++registered;
  if (dispatcher->SetFunction(0x82F037A0u, sub_82F037A0)) ++registered;
  if (dispatcher->SetFunction(0x82F2A270u, sub_82F2A270)) ++registered;
  if (dispatcher->SetFunction(0x82F2E0A0u, sub_82F2E0A0)) ++registered;
  if (dispatcher->SetFunction(0x82F30900u, sub_82F30900)) ++registered;
  if (dispatcher->SetFunction(0x82F3CFA8u, sub_82F3CFA8)) ++registered;
  if (dispatcher->SetFunction(0x82F3DAE4u, sub_82F3DAE4)) ++registered;
  if (dispatcher->SetFunction(0x82F443B0u, sub_82F443B0)) ++registered;
  if (dispatcher->SetFunction(0x82F443DCu, sub_82F443DC)) ++registered;
  if (dispatcher->SetFunction(0x82F8B494u, sub_82F8B494)) ++registered;
  if (dispatcher->SetFunction(0x82F9A2DCu, sub_82F9A2DC)) ++registered;
  if (dispatcher->SetFunction(0x82F9A45Cu, sub_82F9A45C)) ++registered;
  if (dispatcher->SetFunction(0x83007B8Cu, sub_83007B8C)) ++registered;
  if (dispatcher->SetFunction(0x83008EC0u, sub_83008EC0)) ++registered;
  if (dispatcher->SetFunction(0x830A6FA0u, sub_830A6FA0)) ++registered;
  if (dispatcher->SetFunction(0x830A6FB0u, sub_830A6FB0)) ++registered;
  if (dispatcher->SetFunction(0x830A6FD4u, sub_830A6FD4)) ++registered;
  if (dispatcher->SetFunction(0x830AEE5Cu, sub_830AEE5C)) ++registered;
  if (dispatcher->SetFunction(0x830AEE80u, sub_830AEE80)) ++registered;
  if (dispatcher->SetFunction(0x830AEEA8u, sub_830AEEA8)) ++registered;
  if (dispatcher->SetFunction(0x830B666Cu, sub_830B666C)) ++registered;
  if (dispatcher->SetFunction(0x830C48B8u, sub_830C48B8)) ++registered;
  if (dispatcher->SetFunction(0x830C48D0u, sub_830C48D0)) ++registered;
  if (dispatcher->SetFunction(0x830C6CA0u, sub_830C6CA0)) ++registered;
  if (dispatcher->SetFunction(0x830C6CB0u, sub_830C6CB0)) ++registered;
  if (dispatcher->SetFunction(0x830E1008u, sub_830E1008)) ++registered;
  if (dispatcher->SetFunction(0x830E2160u, sub_830E2160)) ++registered;
  if (dispatcher->SetFunction(0x830E2190u, sub_830E2190)) ++registered;
  if (dispatcher->SetFunction(0x830F80F8u, sub_830F80F8)) ++registered;
  if (dispatcher->SetFunction(0x830F810Cu, sub_830F810C)) ++registered;
  if (dispatcher->SetFunction(0x830F8464u, sub_830F8464)) ++registered;
  if (dispatcher->SetFunction(0x830F85A4u, sub_830F85A4)) ++registered;
  if (dispatcher->SetFunction(0x830F8C84u, sub_830F8C84)) ++registered;
  if (dispatcher->SetFunction(0x830FDE80u, sub_830FDE80)) ++registered;
  if (dispatcher->SetFunction(0x830FDF20u, sub_830FDF20)) ++registered;
  if (dispatcher->SetFunction(0x830FDF98u, sub_830FDF98)) ++registered;
  if (dispatcher->SetFunction(0x830FE010u, sub_830FE010)) ++registered;
  if (dispatcher->SetFunction(0x830FE088u, sub_830FE088)) ++registered;
  if (dispatcher->SetFunction(0x830FE100u, sub_830FE100)) ++registered;
  if (dispatcher->SetFunction(0x830FE894u, sub_830FE894)) ++registered;
  if (dispatcher->SetFunction(0x830FEC80u, sub_830FEC80)) ++registered;
  if (dispatcher->SetFunction(0x83100484u, sub_83100484)) ++registered;
  if (dispatcher->SetFunction(0x831005D0u, sub_831005D0)) ++registered;
  if (dispatcher->SetFunction(0x83100994u, sub_83100994)) ++registered;
  if (dispatcher->SetFunction(0x83100BE8u, sub_83100BE8)) ++registered;
  if (dispatcher->SetFunction(0x8310221Cu, sub_8310221C)) ++registered;
  if (dispatcher->SetFunction(0x831022A8u, sub_831022A8)) ++registered;
  if (dispatcher->SetFunction(0x83102320u, sub_83102320)) ++registered;
  if (dispatcher->SetFunction(0x8310241Cu, sub_8310241C)) ++registered;
  if (dispatcher->SetFunction(0x83106C24u, sub_83106C24)) ++registered;
  if (dispatcher->SetFunction(0x8312F6DCu, sub_8312F6DC)) ++registered;
  if (dispatcher->SetFunction(0x8312F6ECu, sub_8312F6EC)) ++registered;
  if (dispatcher->SetFunction(0x8312F720u, sub_8312F720)) ++registered;
  if (dispatcher->SetFunction(0x8314D2D8u, sub_8314D2D8)) ++registered;
  if (dispatcher->SetFunction(0x8314D350u, sub_8314D350)) ++registered;
  if (dispatcher->SetFunction(0x8314D3C8u, sub_8314D3C8)) ++registered;
  if (dispatcher->SetFunction(0x8314D440u, sub_8314D440)) ++registered;
  if (dispatcher->SetFunction(0x8314D4B8u, sub_8314D4B8)) ++registered;
  if (dispatcher->SetFunction(0x8314D5B8u, sub_8314D5B8)) ++registered;
  if (dispatcher->SetFunction(0x8314DF78u, sub_8314DF78)) ++registered;
  if (dispatcher->SetFunction(0x8314E150u, sub_8314E150)) ++registered;
  if (dispatcher->SetFunction(0x8314EDA0u, sub_8314EDA0)) ++registered;
  if (dispatcher->SetFunction(0x8314F084u, sub_8314F084)) ++registered;
  if (dispatcher->SetFunction(0x831502A0u, sub_831502A0)) ++registered;
  if (dispatcher->SetFunction(0x83150E28u, sub_83150E28)) ++registered;
  if (dispatcher->SetFunction(0x83150EC0u, sub_83150EC0)) ++registered;
  if (dispatcher->SetFunction(0x83150F58u, sub_83150F58)) ++registered;
  if (dispatcher->SetFunction(0x83152A64u, sub_83152A64)) ++registered;
  if (dispatcher->SetFunction(0x831539B0u, sub_831539B0)) ++registered;
  if (dispatcher->SetFunction(0x83156334u, sub_83156334)) ++registered;
  if (dispatcher->SetFunction(0x831E79A4u, sub_831E79A4)) ++registered;
  if (dispatcher->SetFunction(0x831E7AF4u, sub_831E7AF4)) ++registered;
  if (dispatcher->SetFunction(0x831ECD3Cu, sub_831ECD3C)) ++registered;
  REXLOG_INFO("fh1nx: registered {}/368 orphan/indirect guest functions (base)", registered);
}

}  // namespace fh1nx
