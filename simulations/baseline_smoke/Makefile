# Baseline smoke test: Orchestra vs. 6P/sf-simple (MSF stand-in).
#   make node.cooja TARGET=cooja SCHED=orchestra
#   make node.cooja TARGET=cooja SCHED=sixtop
CONTIKI_PROJECT = node
all: $(CONTIKI_PROJECT)

CONTIKI = ../../third_party/contiki-ng
SCHED ?= orchestra

MAKE_MAC = MAKE_MAC_TSCH
MAKE_NET = MAKE_NET_IPV6
MAKE_ROUTING = MAKE_ROUTING_RPL_LITE

include $(CONTIKI)/Makefile.dir-variables
MODULES += $(CONTIKI_NG_SERVICES_DIR)/simple-energest

ifeq ($(SCHED),orchestra)
  MODULES += $(CONTIKI_NG_SERVICES_DIR)/orchestra
  CFLAGS += -DWITH_ORCHESTRA=1
  CFLAGS += -DORCHESTRA_CONF_RULES="{&eb_per_time_source,&unicast_per_neighbor_rpl_ns,&default_common}"
else ifeq ($(SCHED),sixtop)
  MODULES += $(CONTIKI_NG_MAC_DIR)/tsch/sixtop
  # sf-simple is used directly from the pinned Contiki-NG tree (not copied).
  PROJECTDIRS += $(CONTIKI)/examples/6tisch/sixtop
  PROJECT_SOURCEFILES += sf-simple.c
  CFLAGS += -DWITH_SIXTOP=1
else
  $(error SCHED must be 'orchestra' or 'sixtop')
endif

include $(CONTIKI)/Makefile.include
