#ifndef PROJECT_CONF_H_
#define PROJECT_CONF_H_

/* TSCH is started explicitly by the application (after root_start()). */
#define TSCH_CONF_AUTOSTART 0
#define IEEE802154_CONF_PANID 0x5c4c

/* Per-slot TSCH log: one line per TX/RX cell activity (cell usage metric). */
#define TSCH_LOG_CONF_PER_SLOT 1

/* Energy accounting (simple-energest periodic summaries). */
#define ENERGEST_CONF_ON 1
#define SIMPLE_ENERGEST_CONF_PERIOD (60 * CLOCK_SECOND)

#if WITH_SIXTOP
/* 6TiSCH minimal schedule (slotframe 0) + 6P/sf-simple negotiated cells. */
#define TSCH_CONF_WITH_SIXTOP 1
#define TSCH_SCHEDULE_CONF_DEFAULT_LENGTH 11
#endif

#if WITH_ORCHESTRA
#define TSCH_SCHEDULE_CONF_WITH_6TISCH_MINIMAL 0
#endif

#define LOG_CONF_LEVEL_RPL  LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_TCPIP LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_IPV6 LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_6LOWPAN LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_MAC  LOG_LEVEL_INFO
#define LOG_CONF_LEVEL_FRAMER LOG_LEVEL_WARN
#define LOG_CONF_LEVEL_6TOP LOG_LEVEL_INFO

#endif /* PROJECT_CONF_H_ */
