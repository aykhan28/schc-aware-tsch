# Phase 2 smoke test: Orchestra vs. MSF vs. SCHC-aware over the SCHC layer.
#   make node.cooja TARGET=cooja SCHED=orchestra|msf|schc_aware
CONTIKI_PROJECT = node
all: $(CONTIKI_PROJECT)

CONTIKI = ../../third_party/contiki-ng
SRC     = ../../src
SCHED  ?= orchestra

MAKE_MAC = MAKE_MAC_TSCH
MAKE_NET = MAKE_NET_IPV6
MAKE_ROUTING = MAKE_ROUTING_RPL_LITE

include $(CONTIKI)/Makefile.dir-variables
MODULES += $(CONTIKI_NG_SERVICES_DIR)/simple-energest

# SCHC layer (shared by all schedulers)
PROJECTDIRS += $(SRC)/schc
PROJECT_SOURCEFILES += schc_bitbuf.c schc_rules.c schc_comp.c schc_frag.c \
                       schc_tsch_if.c schc.c schc_net.c

ifeq ($(SCHED),orchestra)
  MODULES += $(CONTIKI_NG_SERVICES_DIR)/orchestra
  CFLAGS += -DSCHED_ORCHESTRA=1
  CFLAGS += -DORCHESTRA_CONF_RULES="{&eb_per_time_source,&unicast_per_neighbor_rpl_ns,&default_common}"
else ifeq ($(SCHED),msf)
  MODULES += $(CONTIKI_NG_MAC_DIR)/tsch/sixtop
  PROJECTDIRS += $(SRC)/sched/msf
  PROJECT_SOURCEFILES += msf.c
  CFLAGS += -DSCHED_MSF=1
else ifeq ($(SCHED),schc_aware)
  MODULES += $(CONTIKI_NG_MAC_DIR)/tsch/sixtop
  PROJECTDIRS += $(SRC)/sched/msf $(SRC)/sched/schc-aware
  PROJECT_SOURCEFILES += msf.c schc_aware.c
  CFLAGS += -DSCHED_MSF=1 -DSCHED_SCHC_AWARE=1
else
  $(error SCHED must be 'orchestra', 'msf' or 'schc_aware')
endif

include $(CONTIKI)/Makefile.include
