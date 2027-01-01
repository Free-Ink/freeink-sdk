#pragma once

#include "PanelDriver.h"

#if FREEINK_DRIVER_SSD1677
#include "Ssd1677Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Ssd1677Driver, freeink::EpdBus>);
#endif
#if FREEINK_DEVICE_PICCO || FREEINK_DEVICE_STICKY
#include "Ssd2677Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Ssd2677Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_UC8253_X3
#include "Uc8253X3Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Uc8253X3Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_UC8279
#include "Uc8279Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Uc8279Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_UC8179
#include "Uc8179Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Uc8179Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_UC8279_X4
#include "Uc8279X4Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Uc8279X4Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_UC8279C
#include "Uc8279cA4Driver.h"
static_assert(freeink::EpdDriverContract<freeink::Uc8279cA4Driver, freeink::EpdBus>);
#endif
#if FREEINK_DRIVER_PAPER_MONO
#include "PaperMonoDriver.h"
static_assert(freeink::EpdDriverContract<freeink::PaperMonoDriver, freeink::EpdBus>);
#endif
