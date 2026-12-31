#pragma once

// Network task only. Association happens asynchronously with bounded retries.
void wifiConnect();
void wifiReconnectIfNeeded();
