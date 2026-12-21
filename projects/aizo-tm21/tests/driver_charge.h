// Host stub for the subset of the AB202x charger driver used by the board.
typedef enum {
    CHARGE_DC_STATUS_OFF, CHARGE_DC_STATUS_ONLINE_BUT_ERR, CHARGE_DC_STATUS_ONLINE
} CHARGE_DC_STATUS_TYPEDEF;
enum {
    CHARGE_STA_UNINIT, CHARGE_STA_OFF, CHARGE_STA_OFF_BUT_DC_IN,
    CHARGE_STA_ON_TRICKLE, CHARGE_STA_ON_CON_CURR, CHARGE_STA_ON_CON_VOL
};
enum { CHARGE_CUR_5mA, CHARGE_CUTOFF_CUR_2mA5, CHARGE_CUTOFF_VOL_4V2,
       CHARGE_MODE_FULL_DISCONNECT, CHARGE_DCIN_RESET_DIS, ENABLE, CHARGE_PWRUP_CUR_5mA };
typedef struct {
    int const_curr, trick_curr, trick_curr_en, cutoff_curr, cutoff_volt, dcin_reset, mode;
} charge_init_typedef;
void charge_deinit(void);
void charge_init(charge_init_typedef *);
void charge_process(void);
void charge_pwrup_charge_cur_sel(int);
void charge_cutoff_vol_to_stop_time_set(u16);
u8 charge_get_status(void);
CHARGE_DC_STATUS_TYPEDEF charge_detect_dc(void);
void charge_status_update(u8);
void lowpwr_pwroff_delay_reset(void);
void lowpwr_sleep_delay_reset(void);
