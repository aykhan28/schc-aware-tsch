# Phase 2 smoke test: Orchestra vs. MSF vs. SCHC-aware over the SCHC layer.
#   make node.cooja TARGET=cooja SCHED=orchestra|msf|schc_aware
CONTIKI_PROJECT = node
all: $(CONTIKI_PROJECT)

CONTIKI ?= ../../third_party/contiki-ng
SRC     ?= ../../src
SCHED  ?= orchestra

# Optional traffic profile (Phase 3 matrix), e.g. PROFILE_FLAGS="-DTELEM_S=20"
CFLAGS += $(PROFILE_FLAGS)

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
  # ORCHESTRA_STOCK=1 selects the unmodified in-tree unicast rule.
  ifeq ($(ORCHESTRA_STOCK),1)
    ORCHESTRA_UC_RULE = unicast_per_neighbor_rpl_ns
  else
    PROJECTDIRS += $(SRC)/sched/orchestra
    PROJECT_SOURCEFILES += orchestra-rule-unicast-ns-fixed.c
    ORCHESTRA_UC_RULE = unicast_ns_fixed
    CFLAGS += -DORCHESTRA_UC_RULE_DECL=unicast_ns_fixed
  endif
  CFLAGS += -DORCHESTRA_CONF_RULES="{&eb_per_time_source,&$(ORCHESTRA_UC_RULE),&default_common}"
else ifeq ($(SCHED),msf)
  MODULES += $(CONTIKI_NG_MAC_DIR)/tsch/sixtop
  PROJECTDIRS += $(SRC)/sched/msf
  PROJECT_SOURCEFILES += msf.c msf_hash.c
  CFLAGS += -DSCHED_MSF=1
else ifeq ($(SCHED),schc_aware)
  MODULES += $(CONTIKI_NG_MAC_DIR)/tsch/sixtop
  PROJECTDIRS += $(SRC)/sched/msf $(SRC)/sched/schc-aware
  PROJECT_SOURCEFILES += msf.c msf_hash.c schc_aware.c sa_cells.c
  CFLAGS += -DSCHED_MSF=1 -DSCHED_SCHC_AWARE=1
else
  $(error SCHED must be 'orchestra', 'msf' or 'schc_aware')
endif

include $(CONTIKI)/Makefile.include
