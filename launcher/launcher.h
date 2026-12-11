// SCIV Online Launcher - interface.
#pragma once

struct ImFont;

struct LauncherFonts {
  ImFont* regular = nullptr;
  ImFont* bold = nullptr;
  ImFont* title = nullptr;
};

void LauncherInit(const LauncherFonts& fonts);
void LauncherFrame();
void LauncherShutdown();
