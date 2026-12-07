
void FUN_ram_042e3bbe(uint param_1,short *param_2,uint param_3)

{
  short sVar1;
  short sVar2;
  undefined2 uVar3;
  int iVar4;
  undefined4 uVar5;
  uint uVar6;
  undefined4 uVar7;
  char *pcVar8;
  undefined1 auStack_18 [8];
  
  gp = &DAT_ram_02011688;
  if (param_1 == 5) {
    if ((param_2 == (short *)0x0) || (param_3 != 6)) {
      iVar4 = FUN_ram_02003d5e(0xe6,5);
      if (iVar4 == 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      uVar5 = FUN_ram_042e383a();
      pcVar8 = s__T_0x_08X__app_wear_fit_c_519____ram_04390520;
      goto LAB_ram_042e3e96;
    }
    sVar1 = param_2[2];
    sVar2 = *param_2;
    if (sVar1 != 1) {
      iVar4 = FUN_ram_02003d5e(0xe6,5);
      if (iVar4 == 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      uVar5 = FUN_ram_042e383a();
      FUN_ram_02003fc2(0xe6,s__T_0x_08X__app_wear_fit_c_428____ram_04390588,uVar5,sVar2,sVar1);
      return;
    }
    if (sVar2 != 0x5204) {
      gp = &DAT_ram_02011688;
      return;
    }
    if ((char)param_2[1] != '\0') {
      gp = &DAT_ram_02011688;
      return;
    }
    FUN_ram_042e3ab4();
    goto LAB_ram_042e3d28;
  }
  if (param_1 < 6) {
    if (param_1 == 3) {
      uVar3 = FUN_ram_04215c9a();
      uVar5 = FUN_ram_04319996();
      FUN_ram_042d7b34(7,7,0,1,uVar3,uVar5,1);
      iVar4 = FUN_ram_04233644();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      FUN_ram_04215c9a();
      iVar4 = FUN_ram_04319996();
      if (iVar4 == 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      iVar4 = FUN_ram_043199be();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      uVar6 = FUN_ram_04214c9a();
      if (3 < uVar6) {
        FUN_ram_04215ae8(auStack_18);
        FUN_ram_04318052(auStack_18);
      }
      FUN_ram_0421b552();
      FUN_ram_04215158();
      return;
    }
    if (param_1 == 4) {
      uVar5 = FUN_ram_04319996();
      uVar7 = FUN_ram_04241af6();
      FUN_ram_042d7b34(7,7,0,2,0,uVar5,uVar7);
      FUN_ram_04225680(0x1f76);
      FUN_ram_04241bd6(1);
      return;
    }
    if (param_1 == 1) {
      iVar4 = FUN_ram_0428ad1a();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      iVar4 = FUN_ram_04319996();
      if (iVar4 == 0) {
        iVar4 = FUN_ram_043199be();
        if ((iVar4 == 0) && (iVar4 = FUN_ram_04241af6(), iVar4 == 0)) {
          iVar4 = FUN_ram_02003d5e(0xe6,5);
          if (iVar4 != 0) {
            uVar5 = FUN_ram_042e383a();
            FUN_ram_02003d9c(0xe6,5,0x60003844,1,uVar5);
          }
          FUN_ram_04225680(1000);
          uVar5 = 4000;
          goto LAB_ram_042e3d78;
        }
      }
      else {
        uVar5 = FUN_ram_04241af6();
        FUN_ram_042d7b34(6,7,0,1,0,1,uVar5);
        FUN_ram_042e3ab4();
        iVar4 = FUN_ram_042e38ca();
        if (iVar4 != 0) {
          FUN_ram_042e3ba6(7);
          uVar5 = 0;
LAB_ram_042e3d78:
          FUN_ram_042def00(0x37,uVar5);
        }
      }
LAB_ram_042e3d28:
      uVar5 = 0;
LAB_ram_042e3d34:
      FUN_ram_0424b156(uVar5);
      return;
    }
    if (param_1 == 2) {
      iVar4 = FUN_ram_0428ad1a();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      iVar4 = FUN_ram_04233644();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      iVar4 = FUN_ram_04319996();
      if (iVar4 != 0) {
        uVar5 = FUN_ram_04241af6();
        FUN_ram_042d7b34(6,7,0,0,0,1,uVar5);
        FUN_ram_042e3ab4();
        iVar4 = FUN_ram_042e3b20();
        if (iVar4 == 0) {
          iVar4 = FUN_ram_02003d5e(0xe6,5);
          if (iVar4 != 0) {
            uVar5 = FUN_ram_042e383a();
            FUN_ram_02003d9c(0xe6,5,0x60003840,1,uVar5);
          }
          goto LAB_ram_042e3d28;
        }
        FUN_ram_042e3ba6(6);
      }
      uVar5 = 1;
      goto LAB_ram_042e3d34;
    }
  }
  else {
    if (param_1 == 8) {
      iVar4 = FUN_ram_042e3904();
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      FUN_ram_042e3a48(DAT_ram_0205b0a4,s_bt_feature_check_ram_0439050c);
LAB_ram_042e3cb6:
      FUN_ram_042e3b20();
      return;
    }
    if (param_1 < 9) {
      if (param_1 == 6) {
        iVar4 = FUN_ram_04233644();
        if (iVar4 == 0) {
          FUN_ram_042de326(5,1);
          return;
        }
        gp = &DAT_ram_02011688;
        return;
      }
      if (param_1 == 7) {
        iVar4 = FUN_ram_042e38ca();
        if (iVar4 == 0) {
          gp = &DAT_ram_02011688;
          return;
        }
        FUN_ram_042ddce0(4,0);
        return;
      }
    }
    else if (param_1 == 9) {
      iVar4 = FUN_ram_042e3904();
      if (iVar4 == 0) {
        FUN_ram_042e3ba6(3);
        return;
      }
      FUN_ram_042e3a48(DAT_ram_0205b0a0,s_bt_disable_ram_043903c4);
      FUN_ram_042366e8(0x31,4);
      iVar4 = FUN_ram_042e39a6(DAT_ram_0205b0a4,15000,s_bt_feature_check_ram_0439050c);
      if (iVar4 != 0) {
        gp = &DAT_ram_02011688;
        return;
      }
      iVar4 = FUN_ram_02003d5e(0xe6,5);
      if (iVar4 != 0) {
        uVar5 = FUN_ram_042e383a();
        FUN_ram_02003d9c(0xe6,5,0x60003848,1,uVar5);
      }
      goto LAB_ram_042e3cb6;
    }
  }
  iVar4 = FUN_ram_02003d5e(0xe6,5);
  if (iVar4 == 0) {
    return;
  }
  uVar5 = FUN_ram_042e383a();
  pcVar8 = s__T_0x_08X__app_wear_fit_c_558____ram_043905e8;
  param_3 = param_1;
LAB_ram_042e3e96:
  FUN_ram_02003fc2(0xe6,pcVar8,uVar5,param_3);
  return;
}

