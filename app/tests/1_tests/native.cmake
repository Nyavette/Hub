hub_suite(HubIntegration integration 1
  self_update_exit
  hub_release_download
  download_update_digest
  update_stop
  update_cancel
  settings
  buttons
  launch_responsive
  install_responsive
  check_updates
  idle)
hub_suite(DirectTests direct 1 launch_tool)
hub_suite(StopTests stop 1 stop_normal stop_veto stop_unresponsive)
target_sources(DirectTests PRIVATE src/repository.cpp)
