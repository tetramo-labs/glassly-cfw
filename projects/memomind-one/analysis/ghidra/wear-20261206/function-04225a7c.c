
void FUN_ram_04225a7c(uint param_1,byte *param_2,int param_3)

{
  byte bVar1;
  int iVar2;
  undefined4 uVar3;
  
  gp = &DAT_ram_02011688;
  if (param_1 == 0x80) {
    if ((param_2 != (byte *)0x0) && (param_3 != 0)) {
      DAT_ram_02011a71 = *param_2 >> 1 & 1;
    }
  }
  else if (param_1 < 0x81) {
    if (param_1 == 1) {
      if ((param_2 != (byte *)0x0) && (param_3 != 0)) {
        bVar1 = *param_2;
        DAT_ram_02011a70 = bVar1;
        if ((DAT_ram_02011624 != '\0') && (iVar2 = FUN_ram_0421111c(), iVar2 == 0)) {
          FUN_ram_02003d9c(0xe0,3,0x600013e4,2,DAT_ram_02011624 != '\0',DAT_ram_02011a70);
          FUN_ram_02003d9c(0xe0,3,0x600013e8,1,bVar1);
          if (DAT_ram_02011624 != '\0') {
            if (bVar1 == 0) {
              FUN_ram_0425add2(8,0,0,0);
              uVar3 = 0x42d;
            }
            else {
              FUN_ram_0425add2(8,1,0,0);
              uVar3 = 0x42c;
            }
            FUN_ram_04225680(uVar3);
          }
          FUN_ram_042db782(bVar1);
          return;
        }
      }
    }
    else if (param_1 == 2) {
      FUN_ram_0434238c();
      return;
    }
  }
  else if (param_1 == 0x81) {
    if ((param_2 != (byte *)0x0) && (param_3 != 0)) {
      FUN_ram_02003d9c(0xe0,3,0x600013ec,2,*param_2 & 1,*param_2 >> 1 & 1);
      bVar1 = *param_2 >> 1 & 1;
      if (DAT_ram_02011a71 != bVar1) {
        DAT_ram_02011a71 = bVar1;
        FUN_ram_042db78e();
        return;
      }
    }
  }
  else if (((param_1 == 0x82) && (param_2 != (byte *)0x0)) && (param_3 != 0)) {
    FUN_ram_04225a20(*param_2);
    return;
  }
  return;
}

