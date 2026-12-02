#pragma once
void panel_boot(void);
void panel_ready(void);
void panel_statistics(unsigned *fps, unsigned *microseconds);
#ifdef WIND_PANEL_ACCEPTANCE
void panel_acceptance(const char *arg);
#endif
