
void FUN_ram_042e3ff2(void)

{
  int iVar1;
  undefined4 uVar2;
  
  gp = &DAT_ram_02011688;
  if (DAT_ram_0205b09c == 0) {
    DAT_ram_0205b09c = FUN_ram_0200f45a(0xe1,0,FUN_ram_042e3f78,0);
  }
  if (DAT_ram_0205b0a0 == 0) {
    DAT_ram_0205b0a0 = FUN_ram_0200f45a(0xe1,0,FUN_ram_042e3f68,0);
  }
  if (DAT_ram_0205b0a4 == 0) {
    DAT_ram_0205b0a4 = FUN_ram_0200f45a(0xe1,1,FUN_ram_042e3f58,0);
  }
  FUN_ram_04235ffa(0x31,FUN_ram_042e3bbe);
  FUN_ram_0422aa3c(0x5204,FUN_ram_042e3852,s_bt_wear_fit_ram_04390630);
  if ((((DAT_ram_0205b09c == 0) || (DAT_ram_0205b0a0 == 0)) || (DAT_ram_0205b0a4 == 0)) &&
     (iVar1 = FUN_ram_02003d5e(0xe6,5), iVar1 != 0)) {
    uVar2 = FUN_ram_042e383a();
    FUN_ram_02003d9c(0xe6,5,0x6000384c,1,uVar2);
    return;
  }
  return;
}

