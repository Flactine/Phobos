#pragma once

// Discard transient light contributions and terrain palette versions on scenario clear.
void LightConv_Reset();

// Before the tactical background pass decides whether any terrain needs drawing.
void LightConv_BeforeBackground(bool fullRedraw);
