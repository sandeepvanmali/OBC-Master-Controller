
#ifndef OBC_ETHERNET_LINK_H
#define OBC_ETHERNET_LINK_H

#include "config.h"
#include "host_manager.h"

// Initialize Ethernet and connect to PC
bool initializeEthernetLink();

// Check TCP connection
bool ethernetLinkConnected();

// Return host communication callbacks
const HostLink &getEthernetHostLink();

#endif
