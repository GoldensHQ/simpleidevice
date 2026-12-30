# API reference

Generated from the headers in `include/simpleidevice/`. Every public
`sid_*` function is listed here.

## afc

Header: `include/simpleidevice/afc.h`

| Function | Signature |
| --- | --- |
| `sid_afc_new` | `sid_error_t sid_afc_new(sid_device_t *device, sid_afc_t **afc)` |
| `sid_afc_free` | `void sid_afc_free(sid_afc_t *afc)` |
| `sid_afc_listdir` | `sid_error_t sid_afc_listdir(sid_afc_t *afc, const char *path, char ***entries)` |
| `sid_afc_read_file` | `sid_error_t sid_afc_read_file(sid_afc_t *afc, const char *path, void **data, uint64_t *size)` |
| `sid_afc_write_file` | `sid_error_t sid_afc_write_file(sid_afc_t *afc, const char *path, const void *data, uint64_t size)` |
| `sid_afc_read_to_file` | `sid_error_t sid_afc_read_to_file(sid_afc_t *afc, const char *path, const char *local_path)` |
| `sid_afc_write_from_file` | `sid_error_t sid_afc_write_from_file(sid_afc_t *afc, const char *path, const char *local_path)` |
| `sid_afc_remove` | `sid_error_t sid_afc_remove(sid_afc_t *afc, const char *path)` |
| `sid_afc_remove_recursive` | `sid_error_t sid_afc_remove_recursive(sid_afc_t *afc, const char *path)` |
| `sid_afc_mkdir` | `sid_error_t sid_afc_mkdir(sid_afc_t *afc, const char *path)` |
| `sid_afc_mkdir_p` | `sid_error_t sid_afc_mkdir_p(sid_afc_t *afc, const char *path)` |
| `sid_afc_rename` | `sid_error_t sid_afc_rename(sid_afc_t *afc, const char *from, const char *to)` |
| `sid_afc_stat` | `sid_error_t sid_afc_stat(sid_afc_t *afc, const char *path, sid_afc_file_info_t *info)` |
| `sid_afc_get_device_info` | `sid_error_t sid_afc_get_device_info(sid_afc_t *afc, sid_afc_device_info_t *info)` |
| `sid_afc_device_info_free` | `void sid_afc_device_info_free(sid_afc_device_info_t *info)` |
| `sid_afc_get_link_target` | `sid_error_t sid_afc_get_link_target(sid_afc_t *afc, const char *path, char **target)` |
| `sid_afc_stream_open` | `sid_error_t sid_afc_stream_open(sid_afc_t *afc, const char *path, int mode, uint64_t *handle)` |
| `sid_afc_stream_read` | `sid_error_t sid_afc_stream_read(sid_afc_t *afc, uint64_t handle, void *buffer, uint32_t length, uint32_t *read_bytes)` |
| `sid_afc_stream_write` | `sid_error_t sid_afc_stream_write(sid_afc_t *afc, uint64_t handle, const void *buffer, uint32_t length, uint32_t *written_bytes)` |
| `sid_afc_stream_close` | `sid_error_t sid_afc_stream_close(sid_afc_t *afc, uint64_t handle)` |
| `sid_afc_exists` | `sid_error_t sid_afc_exists(sid_afc_t *afc, const char *path, int *exists)` |
| `sid_afc_get_size` | `sid_error_t sid_afc_get_size(sid_afc_t *afc, const char *path, uint64_t *size)` |
| `sid_afc_push` | `sid_error_t sid_afc_push(sid_afc_t *afc, const char *local_path, const char *remote_path, sid_progress_cb_t progress, void *user)` |
| `sid_afc_pull` | `sid_error_t sid_afc_pull(sid_afc_t *afc, const char *remote_path, const char *local_path, sid_progress_cb_t progress, void *user)` |

## apple_id

Header: `include/simpleidevice/apple_id.h`

| Function | Signature |
| --- | --- |
| `sid_anisette_fetch_servers` | `sid_error_t sid_anisette_fetch_servers(sid_anisette_server_t **servers, size_t *count)` |
| `sid_anisette_servers_free` | `void sid_anisette_servers_free(sid_anisette_server_t *servers, size_t count)` |
| `sid_anisette_new` | `sid_error_t sid_anisette_new(sid_anisette_t **out)` |
| `sid_anisette_free` | `void sid_anisette_free(sid_anisette_t *anisette)` |
| `sid_anisette_set_urls` | `sid_error_t sid_anisette_set_urls(sid_anisette_t *anisette, const char *const *urls, size_t count)` |
| `sid_anisette_load_servers` | `sid_error_t sid_anisette_load_servers(sid_anisette_t *anisette)` |
| `sid_anisette_set_state_path` | `sid_error_t sid_anisette_set_state_path(sid_anisette_t *anisette, const char *path)` |
| `sid_anisette_get_client_info` | `sid_error_t sid_anisette_get_client_info(sid_anisette_t *anisette, char **client_info, char **user_agent)` |
| `sid_anisette_get_headers` | `sid_error_t sid_anisette_get_headers(sid_anisette_t *anisette, plist_t *headers)` |
| `sid_anisette_get_cpd` | `sid_error_t sid_anisette_get_cpd(sid_anisette_t *anisette, plist_t *cpd)` |
| `sid_anisette_resync` | `sid_error_t sid_anisette_resync(sid_anisette_t *anisette, const char *sim, plist_t *cpd)` |
| `sid_anisette_free_string` | `void sid_anisette_free_string(char *value)` |
| `sid_apple_id_new` | `sid_error_t sid_apple_id_new(sid_apple_id_t **out, const char *apple_id, sid_anisette_t *anisette, sid_two_factor_callback_t two_factor, void *user_data)` |
| `sid_apple_id_free` | `void sid_apple_id_free(sid_apple_id_t *account)` |
| `sid_apple_id_login` | `sid_error_t sid_apple_id_login(sid_apple_id_t *account, const char *password)` |
| `sid_apple_id_get_app_token` | `sid_error_t sid_apple_id_get_app_token(sid_apple_id_t *account, const char *app, char **token)` |
| `sid_apple_id_get_spd` | `sid_error_t sid_apple_id_get_spd(sid_apple_id_t *account, plist_t *spd)` |
| `sid_apple_id_free_string` | `void sid_apple_id_free_string(char *value)` |

## backup2

Header: `include/simpleidevice/backup2.h`

| Function | Signature |
| --- | --- |
| `sid_backup2_run` | `sid_error_t sid_backup2_run(const sid_backup2_options_t *options)` |
| `sid_backup2_read_info` | `sid_error_t sid_backup2_read_info(const char *backup_directory, const char *udid, plist_t *info)` |
| `sid_backup2_read_manifest` | `sid_error_t sid_backup2_read_manifest(const char *backup_directory, const char *udid, plist_t *manifest)` |

## ca

Header: `include/simpleidevice/ca.h`

| Function | Signature |
| --- | --- |
| `sid_ca_create_keybag_file` | `sid_error_t sid_ca_create_keybag_file(const char *path, const char *organization_name, uint8_t **certificate_out, size_t *certificate_len)` |

## common

Header: `include/simpleidevice/common.h`

| Function | Signature |
| --- | --- |
| `sid_log_configure` | `# ifdef SIMPLEIDEVICE_STATIC # define SIMPLEIDEVICE_API # elif defined(_WIN32) # if defined(SIMPLEIDEVICE_BUILD) || defined(DLL_EXPORT) # define SIMPLEIDEVICE_API __declspec(dllexport) # else # define SIMPLEIDEVICE_API __declspec(dllimport) # endif # elif defined(__GNUC__) || defined(__clang__) # define SIMPLEIDEVICE_API __attribute__((visibility("default"))) # else # define SIMPLEIDEVICE_API # endif #endif #define SIMPLEIDEVICE_VERSION "1.5.1" #ifndef SIMPLEIDEVICE_GIT_COMMIT #define SIMPLEIDEVICE_GIT_COMMIT "dd227d6f1213b4df2594105158f8e0548778743f" #endif #define SIMPLEIDEVICE_VERSION_MAJOR 1 #define SIMPLEIDEVICE_VERSION_MINOR 5 #define SIMPLEIDEVICE_VERSION_PATCH 1 /** * One error space for every simpleidevice call. * * The codes are deliberately coarse: a consumer acts on what kind of failure * happened, not on which of the dozens of upstream enums produced it. The * untouched upstream error text is available through sid_last_error(). */ typedef enum { SID_E_SUCCESS = 0, SID_E_INVALID_ARG, /**< NULL/invalid argument */ SID_E_NO_MEMORY, /**< allocation failed */ SID_E_NOT_FOUND, /**< device, file, app or key does not exist */ SID_E_INVALID_CONF, /**< malformed pair record / configuration */ SID_E_PAIRING_REQUIRED, /**< device is not paired with this host */ SID_E_PASSWORD_REQUIRED, /**< a backup password is needed */ SID_E_DEVICE_LOCKED, /**< device is locked / passcode required */ SID_E_PERMISSION_DENIED, /**< access denied */ SID_E_NOT_SUPPORTED, /**< operation unavailable on this device/service */ SID_E_TIMEOUT, /**< the device did not answer in time */ SID_E_CONNECTION, /**< connection lost or could not be established */ SID_E_IO, /**< local or device I/O failed */ SID_E_NO_SPACE, /**< not enough space on the target */ SID_E_ALREADY_EXISTS, /**< object already exists */ SID_E_DIR_NOT_EMPTY, /**< directory removal target is not empty */ SID_E_BACKUP_PASSWORD, /**< backup password missing or wrong */ SID_E_CRYPTO, /**< encryption/decryption failed */ SID_E_CANCELLED, /**< aborted by the caller */ SID_E_PROTOCOL, /**< device answered with an unexpected message */ SID_E_UNKNOWN, /**< unclassified upstream failure */ SID_E_AUTH_FAILED /**< Apple ID / GrandSlam sign-in was rejected */ } sid_error_t; /** How the device is (or should be) reached. */ typedef enum { SID_CONNECTION_ANY = 0, /**< USB first, network as a fallback */ SID_CONNECTION_USB, /**< usbmuxd only */ SID_CONNECTION_NETWORK /**< network (Wi-Fi) only */ } sid_connection_t; /** * Progress callback. * * @param done units completed so far (bytes for transfers, items otherwise) * @param total total units, or 0 when the total is not known * @param user caller pointer */ typedef void (*sid_progress_cb_t)(uint64_t done, uint64_t total, void *user); /** * Diagnostic log callback. * * @param level 0 = error, 1 = warning, 2 = info, 3 = debug */ typedef void (*sid_log_cb_t)(int level, const char *message, void *user); /** Returns a static description of an error code. */ SIMPLEIDEVICE_API const char *sid_strerror(sid_error_t error); /** * Configures library logging. * * @param console_level 0 = off, 1 = error, 2 = warning, 3 = info, 4 = debug, 5 = trace * @param file_level same scale for the file sink; 0 disables the file * @param path log file path appended to, or NULL to disable it */ SIMPLEIDEVICE_API sid_error_t sid_log_configure(int console_level, int file_level, const char *path)` |
| `sid_log_set_callback` | `void sid_log_set_callback(sid_log_cb_t callback, void *user)` |
| `sid_clear_error` | `const char *sid_last_error(void); /** Clears the thread-local last-error text. */ SIMPLEIDEVICE_API void sid_clear_error(void)` |
| `sid_free` | `void sid_free(void *pointer)` |
| `sid_free_string_list` | `void sid_free_string_list(char **list)` |

## companion_proxy

Header: `include/simpleidevice/companion_proxy.h`

| Function | Signature |
| --- | --- |
| `sid_companion_proxy_new` | `sid_error_t sid_companion_proxy_new(sid_device_t *device, sid_companion_proxy_t **proxy)` |
| `sid_companion_proxy_free` | `void sid_companion_proxy_free(sid_companion_proxy_t *proxy)` |
| `sid_companion_proxy_get_device_registry` | `sid_error_t sid_companion_proxy_get_device_registry(sid_companion_proxy_t *proxy, plist_t *paired_devices)` |
| `sid_companion_proxy_get_value_from_registry` | `sid_error_t sid_companion_proxy_get_value_from_registry(sid_companion_proxy_t *proxy, const char *companion_udid, const char *key, plist_t *value)` |

## debugserver

Header: `include/simpleidevice/debugserver.h`

| Function | Signature |
| --- | --- |
| `sid_debugserver_new` | `sid_error_t sid_debugserver_new(sid_device_t *device, sid_debugserver_t **debugserver)` |
| `sid_debugserver_new_service` | `sid_error_t sid_debugserver_new_service(sid_device_t *device, const char *service_name, sid_debugserver_t **debugserver)` |
| `sid_debugserver_free` | `void sid_debugserver_free(sid_debugserver_t *debugserver)` |
| `sid_debugserver_send_command` | `sid_error_t sid_debugserver_send_command(sid_debugserver_t *debugserver, const char *name, const char *const *argv, size_t argc, char **response)` |
| `sid_debugserver_set_argv` | `sid_error_t sid_debugserver_set_argv(sid_debugserver_t *debugserver, const char *const *argv, size_t argc, char **response)` |
| `sid_debugserver_set_environment` | `sid_error_t sid_debugserver_set_environment(sid_debugserver_t *debugserver, const char *env, char **response)` |
| `sid_debugserver_set_ack_mode` | `sid_error_t sid_debugserver_set_ack_mode(sid_debugserver_t *debugserver, int enabled)` |

## developer

Header: `include/simpleidevice/developer.h`

| Function | Signature |
| --- | --- |
| `sid_developer_new` | `sid_error_t sid_developer_new(sid_developer_t **out, const char *adsid, const char *xcode_token, sid_anisette_t *anisette)` |
| `sid_developer_new_from_apple_id` | `sid_error_t sid_developer_new_from_apple_id(sid_developer_t **out, sid_apple_id_t *account)` |
| `sid_developer_free` | `void sid_developer_free(sid_developer_t *developer)` |
| `sid_developer_list_teams` | `sid_error_t sid_developer_list_teams(sid_developer_t *developer, plist_t *teams_out)` |
| `sid_developer_register_device` | `sid_error_t sid_developer_register_device(sid_developer_t *developer, const char *team_id, const char *udid, const char *name, const char *platform)` |
| `sid_developer_create_certificate` | `sid_error_t sid_developer_create_certificate(sid_developer_t *developer, const char *team_id, const char *machine_name, char **cert_pem_out, char **key_pem_out)` |
| `sid_developer_ensure_app_id` | `sid_error_t sid_developer_ensure_app_id(sid_developer_t *developer, const char *team_id, const char *identifier, const char *name, char **app_id_out)` |
| `sid_developer_download_profile` | `sid_error_t sid_developer_download_profile(sid_developer_t *developer, const char *team_id, const char *app_id_id, char **profile_out, size_t *profile_len)` |
| `sid_developer_free_string` | `void sid_developer_free_string(char *value)` |

## device

Header: `include/simpleidevice/device.h`

| Function | Signature |
| --- | --- |
| `sid_device_list_new` | `sid_error_t sid_device_list_new(sid_device_list_t **list)` |
| `sid_device_list_free` | `void sid_device_list_free(sid_device_list_t *list)` |
| `sid_device_list_count` | `size_t sid_device_list_count(const sid_device_list_t *list)` |
| `sid_device_list_get` | `sid_error_t sid_device_list_get(const sid_device_list_t *list, size_t index, const char **udid, sid_connection_t *connection)` |
| `sid_device_list_find` | `size_t sid_device_list_find(const sid_device_list_t *list, const char *udid)` |
| `sid_device_new` | `sid_error_t sid_device_new(sid_device_t **device, const char *udid, sid_connection_t connection)` |
| `sid_device_new_rsd` | `sid_error_t sid_device_new_rsd(sid_tunnel_t *tunnel, sid_device_t **device)` |
| `sid_device_new_tcp` | `sid_error_t sid_device_new_tcp(const char *host, uint16_t port, const sid_pair_record_t *pair_record, sid_device_t **device)` |
| `sid_device_free` | `void sid_device_free(sid_device_t *device)` |
| `sid_device_connection` | `const char *sid_device_udid(const sid_device_t *device); /** Transport the handle is using. */ SIMPLEIDEVICE_API sid_connection_t sid_device_connection(const sid_device_t *device)` |
| `sid_device_get_value` | `sid_error_t sid_device_get_value(sid_device_t *device, const char *domain, const char *key, plist_t *value)` |
| `sid_device_set_value` | `sid_error_t sid_device_set_value(sid_device_t *device, const char *domain, const char *key, plist_t value)` |
| `sid_device_remove_value` | `sid_error_t sid_device_remove_value(sid_device_t *device, const char *domain, const char *key)` |
| `sid_device_get_info` | `sid_error_t sid_device_get_info(sid_device_t *device, plist_t *info)` |
| `sid_device_query_type` | `sid_error_t sid_device_query_type(sid_device_t *device, char **type)` |
| `sid_device_start_service` | `sid_error_t sid_device_start_service(sid_device_t *device, const char *identifier, uint16_t *port, uint8_t *ssl_enabled)` |
| `sid_device_start_service_with_escrow_bag` | `sid_error_t sid_device_start_service_with_escrow_bag(sid_device_t *device, const char *identifier, uint16_t *port, uint8_t *ssl_enabled)` |
| `sid_device_pair` | `sid_error_t sid_device_pair(sid_device_t *device)` |
| `sid_device_validate_pair` | `sid_error_t sid_device_validate_pair(sid_device_t *device)` |
| `sid_device_unpair` | `sid_error_t sid_device_unpair(sid_device_t *device)` |
| `sid_device_is_paired` | `sid_error_t sid_device_is_paired(sid_device_t *device, int *paired)` |
| `sid_device_start_session` | `sid_error_t sid_device_start_session(sid_device_t *device, const char *host_id, char **session_id, int *ssl_enabled)` |
| `sid_device_stop_session` | `sid_error_t sid_device_stop_session(sid_device_t *device, const char *session_id)` |

## diagnostics

Header: `include/simpleidevice/diagnostics.h`

| Function | Signature |
| --- | --- |
| `sid_diagnostics_new` | `sid_error_t sid_diagnostics_new(sid_device_t *device, sid_diagnostics_t **diagnostics)` |
| `sid_diagnostics_free` | `void sid_diagnostics_free(sid_diagnostics_t *diagnostics)` |
| `sid_diagnostics_request` | `sid_error_t sid_diagnostics_request(sid_diagnostics_t *diagnostics, const char *type, plist_t *result)` |
| `sid_diagnostics_battery` | `sid_error_t sid_diagnostics_battery(sid_diagnostics_t *diagnostics, plist_t *result)` |
| `sid_diagnostics_mobilegestalt` | `sid_error_t sid_diagnostics_mobilegestalt(sid_diagnostics_t *diagnostics, plist_t keys, plist_t *result)` |
| `sid_diagnostics_ioregistry_entry` | `sid_error_t sid_diagnostics_ioregistry_entry(sid_diagnostics_t *diagnostics, const char *entry, const char *entry_class, plist_t *result)` |
| `sid_diagnostics_ioregistry_plane` | `sid_error_t sid_diagnostics_ioregistry_plane(sid_diagnostics_t *diagnostics, const char *plane, plist_t *result)` |
| `sid_diagnostics_restart` | `sid_error_t sid_diagnostics_restart(sid_diagnostics_t *diagnostics, int display_message)` |
| `sid_diagnostics_shutdown` | `sid_error_t sid_diagnostics_shutdown(sid_diagnostics_t *diagnostics, int display_message)` |
| `sid_diagnostics_sleep` | `sid_error_t sid_diagnostics_sleep(sid_diagnostics_t *diagnostics)` |
| `sid_diagnostics_goodbye` | `sid_error_t sid_diagnostics_goodbye(sid_diagnostics_t *diagnostics)` |

## file_relay

Header: `include/simpleidevice/file_relay.h`

| Function | Signature |
| --- | --- |
| `sid_file_relay_new` | `sid_error_t sid_file_relay_new(sid_device_t *device, sid_file_relay_t **relay)` |
| `sid_file_relay_free` | `void sid_file_relay_free(sid_file_relay_t *relay)` |
| `sid_file_relay_request_sources` | `sid_error_t sid_file_relay_request_sources(sid_file_relay_t *relay, const char **sources, void **connection, unsigned int timeout_ms)` |

## heartbeat

Header: `include/simpleidevice/heartbeat.h`

| Function | Signature |
| --- | --- |
| `sid_heartbeat_new` | `sid_error_t sid_heartbeat_new(sid_device_t *device, sid_heartbeat_t **heartbeat)` |
| `sid_heartbeat_free` | `void sid_heartbeat_free(sid_heartbeat_t *heartbeat)` |
| `sid_heartbeat_send` | `sid_error_t sid_heartbeat_send(sid_heartbeat_t *heartbeat, plist_t plist)` |
| `sid_heartbeat_receive` | `sid_error_t sid_heartbeat_receive(sid_heartbeat_t *heartbeat, uint32_t timeout_ms, plist_t *plist)` |
| `sid_heartbeat_get_marco` | `sid_error_t sid_heartbeat_get_marco(sid_heartbeat_t *heartbeat, uint32_t timeout_ms, uint64_t *interval)` |
| `sid_heartbeat_send_polo` | `sid_error_t sid_heartbeat_send_polo(sid_heartbeat_t *heartbeat)` |
| `sid_heartbeat_perform` | `sid_error_t sid_heartbeat_perform(sid_heartbeat_t *heartbeat, uint32_t timeout_ms, uint64_t *interval)` |

## house_arrest

Header: `include/simpleidevice/house_arrest.h`

| Function | Signature |
| --- | --- |
| `sid_house_arrest_vend_container` | `sid_error_t sid_house_arrest_vend_container(sid_device_t *device, const char *bundle_id, sid_afc_t **afc)` |
| `sid_house_arrest_vend_documents` | `sid_error_t sid_house_arrest_vend_documents(sid_device_t *device, const char *bundle_id, sid_afc_t **afc)` |

## installation_proxy

Header: `include/simpleidevice/installation_proxy.h`

| Function | Signature |
| --- | --- |
| `sid_instproxy_new` | `sid_error_t sid_instproxy_new(sid_device_t *device, sid_instproxy_t **proxy)` |
| `sid_instproxy_free` | `void sid_instproxy_free(sid_instproxy_t *proxy)` |
| `sid_instproxy_list_apps` | `sid_error_t sid_instproxy_list_apps(sid_instproxy_t *proxy, plist_t *apps)` |
| `sid_instproxy_lookup` | `sid_error_t sid_instproxy_lookup(sid_instproxy_t *proxy, const char *const *bundle_ids, plist_t *result)` |
| `sid_instproxy_install` | `sid_error_t sid_instproxy_install(sid_instproxy_t *proxy, const char *package_path, sid_log_cb_t log, void *user)` |
| `sid_instproxy_install_with_options` | `sid_error_t sid_instproxy_install_with_options(sid_instproxy_t *proxy, const char *package_path, plist_t options, sid_log_cb_t log, void *user)` |
| `sid_instproxy_upgrade` | `sid_error_t sid_instproxy_upgrade(sid_instproxy_t *proxy, const char *package_path, sid_log_cb_t log, void *user)` |
| `sid_instproxy_install_package` | `sid_error_t sid_instproxy_install_package(sid_instproxy_t *proxy, const char *package_path, sid_log_cb_t log, void *user)` |
| `sid_instproxy_upgrade_package` | `sid_error_t sid_instproxy_upgrade_package(sid_instproxy_t *proxy, const char *package_path, sid_log_cb_t log, void *user)` |
| `sid_instproxy_uninstall` | `sid_error_t sid_instproxy_uninstall(sid_instproxy_t *proxy, const char *bundle_id, sid_log_cb_t log, void *user)` |
| `sid_instproxy_get_path` | `sid_error_t sid_instproxy_get_path(sid_instproxy_t *proxy, const char *bundle_id, char **path)` |
| `sid_instproxy_check_capabilities` | `sid_error_t sid_instproxy_check_capabilities(sid_instproxy_t *proxy, const char *const *capabilities, plist_t *result)` |

## keyring

Header: `include/simpleidevice/keyring.h`

| Function | Signature |
| --- | --- |
| `sid_keyring_available` | `int sid_keyring_available(void)` |
| `sid_keyring_set` | `const char *sid_keyring_backend(void); /** Stores @p secret under (service, account), replacing an existing item. */ SIMPLEIDEVICE_API sid_error_t sid_keyring_set(const char *service, const char *account, const char *secret)` |
| `sid_keyring_get` | `sid_error_t sid_keyring_get(const char *service, const char *account, char **secret)` |
| `sid_keyring_delete` | `sid_error_t sid_keyring_delete(const char *service, const char *account)` |
| `sid_keyring_free_string` | `void sid_keyring_free_string(char *value)` |

## misagent

Header: `include/simpleidevice/misagent.h`

| Function | Signature |
| --- | --- |
| `sid_misagent_new` | `sid_error_t sid_misagent_new(sid_device_t *device, sid_misagent_t **misagent)` |
| `sid_misagent_free` | `void sid_misagent_free(sid_misagent_t *misagent)` |
| `sid_misagent_install` | `sid_error_t sid_misagent_install(sid_misagent_t *misagent, const void *profile, size_t size)` |
| `sid_misagent_remove` | `sid_error_t sid_misagent_remove(sid_misagent_t *misagent, const char *profile_id)` |
| `sid_misagent_copy_all` | `sid_error_t sid_misagent_copy_all(sid_misagent_t *misagent, plist_t *profiles)` |
| `sid_misagent_copy` | `sid_error_t sid_misagent_copy(sid_misagent_t *misagent, plist_t *profiles)` |
| `sid_misagent_status` | `int sid_misagent_status(const sid_misagent_t *misagent)` |

## mobileactivation

Header: `include/simpleidevice/mobileactivation.h`

| Function | Signature |
| --- | --- |
| `sid_mobileactivation_new` | `sid_error_t sid_mobileactivation_new(sid_device_t *device, sid_mobileactivation_t **activation)` |
| `sid_mobileactivation_free` | `void sid_mobileactivation_free(sid_mobileactivation_t *activation)` |
| `sid_mobileactivation_get_activation_state` | `sid_error_t sid_mobileactivation_get_activation_state(sid_mobileactivation_t *activation, plist_t *state)` |
| `sid_mobileactivation_create_activation_session_info` | `sid_error_t sid_mobileactivation_create_activation_session_info(sid_mobileactivation_t *activation, plist_t *blob)` |
| `sid_mobileactivation_create_activation_info` | `sid_error_t sid_mobileactivation_create_activation_info(sid_mobileactivation_t *activation, plist_t *info)` |
| `sid_mobileactivation_activate` | `sid_error_t sid_mobileactivation_activate(sid_mobileactivation_t *activation, plist_t activation_record)` |
| `sid_mobileactivation_deactivate` | `sid_error_t sid_mobileactivation_deactivate(sid_mobileactivation_t *activation)` |

## mobileconfig

Header: `include/simpleidevice/mobileconfig.h`

| Function | Signature |
| --- | --- |
| `sid_mobileconfig_new` | `sid_error_t sid_mobileconfig_new(sid_device_t *device, sid_mobileconfig_t **mobileconfig)` |
| `sid_mobileconfig_free` | `void sid_mobileconfig_free(sid_mobileconfig_t *mobileconfig)` |
| `sid_mobileconfig_request` | `sid_error_t sid_mobileconfig_request(sid_mobileconfig_t *mobileconfig, plist_t request, plist_t *response)` |
| `sid_mobileconfig_get_cloud_configuration` | `sid_error_t sid_mobileconfig_get_cloud_configuration(sid_mobileconfig_t *mobileconfig, plist_t *configuration)` |
| `sid_mobileconfig_set_cloud_configuration` | `sid_error_t sid_mobileconfig_set_cloud_configuration(sid_mobileconfig_t *mobileconfig, plist_t configuration)` |

## mounter

Header: `include/simpleidevice/mounter.h`

| Function | Signature |
| --- | --- |
| `sid_mounter_new` | `sid_error_t sid_mounter_new(sid_device_t *device, sid_mounter_t **mounter)` |
| `sid_mounter_free` | `void sid_mounter_free(sid_mounter_t *mounter)` |
| `sid_mounter_copy_devices` | `sid_error_t sid_mounter_copy_devices(sid_mounter_t *mounter, plist_t *devices)` |
| `sid_mounter_lookup_image` | `sid_error_t sid_mounter_lookup_image(sid_mounter_t *mounter, const char *image_type, plist_t *result)` |
| `sid_mounter_is_image_mounted` | `sid_error_t sid_mounter_is_image_mounted(sid_mounter_t *mounter, const char *image_type, int *mounted)` |
| `sid_mounter_upload_image` | `sid_error_t sid_mounter_upload_image(sid_mounter_t *mounter, const char *image_type, const void *image, size_t image_size, const void *signature, size_t signature_size, sid_progress_cb_t progress, void *user)` |
| `sid_mounter_mount_image` | `sid_error_t sid_mounter_mount_image(sid_mounter_t *mounter, const char *image_type, const void *signature, size_t signature_size, const void *trust_cache, size_t trust_cache_size, plist_t info_plist, plist_t options, plist_t *result)` |
| `sid_mounter_mount_path` | `sid_error_t sid_mounter_mount_path(sid_mounter_t *mounter, const char *image_path, const char *image_type, const void *signature, size_t signature_size, plist_t options, plist_t *result)` |
| `sid_mounter_unmount_image` | `sid_error_t sid_mounter_unmount_image(sid_mounter_t *mounter, const char *mount_path)` |
| `sid_mounter_hangup` | `sid_error_t sid_mounter_hangup(sid_mounter_t *mounter)` |
| `sid_mounter_query_developer_mode` | `sid_error_t sid_mounter_query_developer_mode(sid_mounter_t *mounter, int *enabled)` |
| `sid_mounter_query_nonce` | `sid_error_t sid_mounter_query_nonce(sid_mounter_t *mounter, const char *image_type, void **nonce, size_t *nonce_size)` |
| `sid_mounter_query_personalization_identifiers` | `sid_error_t sid_mounter_query_personalization_identifiers(sid_mounter_t *mounter, const char *image_type, plist_t *result)` |
| `sid_mounter_query_personalization_manifest` | `sid_error_t sid_mounter_query_personalization_manifest(sid_mounter_t *mounter, const char *image_type, const void *signature, size_t signature_size, void **manifest, size_t *manifest_size)` |
| `sid_mounter_roll_personalization_nonce` | `sid_error_t sid_mounter_roll_personalization_nonce(sid_mounter_t *mounter)` |
| `sid_mounter_roll_cryptex_nonce` | `sid_error_t sid_mounter_roll_cryptex_nonce(sid_mounter_t *mounter)` |
| `sid_mounter_mount_personalized` | `sid_error_t sid_mounter_mount_personalized(sid_mounter_t *mounter, const void *image, size_t image_size, const void *trust_cache, size_t trust_cache_size, const void *build_manifest, size_t build_manifest_size, plist_t info_plist, uint64_t unique_chip_id, sid_progress_cb_t progress, void *user)` |

## notification_proxy

Header: `include/simpleidevice/notification_proxy.h`

| Function | Signature |
| --- | --- |
| `sid_notification_proxy_new` | `sid_error_t sid_notification_proxy_new(sid_device_t *device, sid_notification_proxy_t **proxy)` |
| `sid_notification_proxy_free` | `void sid_notification_proxy_free(sid_notification_proxy_t *proxy)` |
| `sid_notification_proxy_observe` | `sid_error_t sid_notification_proxy_observe(sid_notification_proxy_t *proxy, const char *notification)` |
| `sid_notification_proxy_observe_many` | `sid_error_t sid_notification_proxy_observe_many(sid_notification_proxy_t *proxy, const char *const *notifications)` |
| `sid_notification_proxy_set_callback` | `sid_error_t sid_notification_proxy_set_callback(sid_notification_proxy_t *proxy, sid_notification_cb_t callback, void *user)` |
| `sid_notification_proxy_post` | `sid_error_t sid_notification_proxy_post(sid_notification_proxy_t *proxy, const char *notification)` |

## pairing

Header: `include/simpleidevice/pairing.h`

| Function | Signature |
| --- | --- |
| `sid_pair_record_from_bytes` | `sid_error_t sid_pair_record_from_bytes(const void *data, size_t size, sid_pair_record_t **record)` |
| `sid_pair_record_read` | `sid_error_t sid_pair_record_read(const char *path, sid_pair_record_t **record)` |
| `sid_pair_record_to_bytes` | `sid_error_t sid_pair_record_to_bytes(const sid_pair_record_t *record, void **data, size_t *size)` |
| `sid_pair_record_write` | `sid_error_t sid_pair_record_write(const sid_pair_record_t *record, const char *path)` |
| `sid_pair_record_free` | `void sid_pair_record_free(sid_pair_record_t *record)` |
| `sid_pair_record_get_string` | `sid_error_t sid_pair_record_get_string(const sid_pair_record_t *record, const char *key, char **value)` |
| `sid_rp_pairing_from_bytes` | `sid_error_t sid_rp_pairing_from_bytes(const void *data, size_t size, sid_rp_pairing_t **pairing)` |
| `sid_rp_pairing_read` | `sid_error_t sid_rp_pairing_read(const char *path, sid_rp_pairing_t **pairing)` |
| `sid_rp_pairing_generate` | `sid_error_t sid_rp_pairing_generate(const char *hostname, sid_rp_pairing_t **pairing)` |
| `sid_rp_pairing_to_bytes` | `sid_error_t sid_rp_pairing_to_bytes(const sid_rp_pairing_t *pairing, void **data, size_t *size)` |
| `sid_rp_pairing_write` | `sid_error_t sid_rp_pairing_write(const sid_rp_pairing_t *pairing, const char *path)` |
| `sid_rp_pairing_set_alt_irk` | `sid_error_t sid_rp_pairing_set_alt_irk(sid_rp_pairing_t *pairing, const void *alt_irk, size_t size)` |
| `sid_rp_pairing_clear_alt_irk` | `sid_error_t sid_rp_pairing_clear_alt_irk(sid_rp_pairing_t *pairing)` |
| `sid_rp_pairing_free` | `const char *sid_rp_pairing_identifier(const sid_rp_pairing_t *pairing); /** Frees a RemotePairing pairing file. NULL is ignored. */ SIMPLEIDEVICE_API void sid_rp_pairing_free(sid_rp_pairing_t *pairing)` |
| `sid_rp_peer_device_free` | `void sid_rp_peer_device_free(sid_rp_peer_device_t *peer)` |
| `sid_rp_pair_network` | `sid_error_t sid_rp_pair_network(const char *host, uint16_t port, const char *host_name, sid_rp_pairing_t *pairing, sid_rp_pin_request_cb_t pin_callback, void *user, int timeout_ms, sid_rp_peer_device_t **peer)` |
| `sid_rp_pair_lockdown` | `sid_error_t sid_rp_pair_lockdown(sid_device_t *device, const char *host_name, sid_rp_pairing_t *pairing, int timeout_ms, sid_rp_peer_device_t **peer)` |
| `sid_pairable_host_accept_with_options` | `sid_error_t sid_pairable_host_accept_with_options(const sid_pairable_host_options_t *options, uint16_t *actual_port, uint8_t *out_host_alt_irk, sid_rp_peer_device_t **out_peer, sid_rp_pairing_t **out_pairing)` |
| `sid_pairable_host_accept` | `sid_error_t sid_pairable_host_accept(const char *name, const char *model, uint16_t port, sid_pairable_host_pin_cb_t pin_callback, void *user, uint16_t *actual_port, uint8_t *out_host_alt_irk, sid_rp_peer_device_t **out_peer, sid_rp_pairing_t **out_pairing)` |
| `sid_rp_auth_tag` | `sid_error_t sid_rp_auth_tag(const uint8_t alt_irk[16], const char *service_identifier, uint8_t out_tag[6])` |

## preboard

Header: `include/simpleidevice/preboard.h`

| Function | Signature |
| --- | --- |
| `sid_preboard_new` | `sid_error_t sid_preboard_new(sid_device_t *device, sid_preboard_t **preboard)` |
| `sid_preboard_free` | `void sid_preboard_free(sid_preboard_t *preboard)` |
| `sid_preboard_create_stashbag` | `sid_error_t sid_preboard_create_stashbag(sid_preboard_t *preboard, plist_t manifest)` |
| `sid_preboard_commit_stashbag` | `sid_error_t sid_preboard_commit_stashbag(sid_preboard_t *preboard, plist_t manifest)` |

## restore

Header: `include/simpleidevice/restore.h`

| Function | Signature |
| --- | --- |
| `sid_restore_new` | `sid_error_t sid_restore_new(sid_device_t *device, sid_restore_t **restore)` |
| `sid_restore_free` | `void sid_restore_free(sid_restore_t *restore)` |
| `sid_restore_query_type` | `sid_error_t sid_restore_query_type(sid_restore_t *restore, char **type, uint64_t *version)` |
| `sid_restore_query_value` | `sid_error_t sid_restore_query_value(sid_restore_t *restore, const char *key, plist_t *value)` |
| `sid_restore_send` | `sid_error_t sid_restore_send(sid_restore_t *restore, plist_t plist)` |
| `sid_restore_receive` | `sid_error_t sid_restore_receive(sid_restore_t *restore, plist_t *plist)` |
| `sid_restore_start_restore` | `sid_error_t sid_restore_start_restore(sid_restore_t *restore, plist_t options, uint64_t version)` |
| `sid_restore_reboot` | `sid_error_t sid_restore_reboot(sid_restore_t *restore)` |
| `sid_restore_goodbye` | `sid_error_t sid_restore_goodbye(sid_restore_t *restore)` |

## reverse_proxy

Header: `include/simpleidevice/reverse_proxy.h`

| Function | Signature |
| --- | --- |
| `sid_reverse_proxy_start` | `sid_error_t sid_reverse_proxy_start(sid_device_t *device, int port)` |
| `sid_reverse_proxy_stop` | `sid_error_t sid_reverse_proxy_stop(void)` |

## screenshot

Header: `include/simpleidevice/screenshot.h`

| Function | Signature |
| --- | --- |
| `sid_screenshot_new` | `sid_error_t sid_screenshot_new(sid_device_t *device, sid_screenshot_t **screenshot)` |
| `sid_screenshot_free` | `void sid_screenshot_free(sid_screenshot_t *screenshot)` |
| `sid_screenshot_take` | `sid_error_t sid_screenshot_take(sid_screenshot_t *screenshot, void **png, uint64_t *size)` |
| `sid_screenshot_save` | `sid_error_t sid_screenshot_save(sid_screenshot_t *screenshot, const char *local_path)` |

## springboard

Header: `include/simpleidevice/springboard.h`

| Function | Signature |
| --- | --- |
| `sid_springboard_new` | `sid_error_t sid_springboard_new(sid_device_t *device, sid_springboard_t **springboard)` |
| `sid_springboard_free` | `void sid_springboard_free(sid_springboard_t *springboard)` |
| `sid_springboard_get_icon_state` | `sid_error_t sid_springboard_get_icon_state(sid_springboard_t *springboard, const char *format_version, plist_t *state)` |
| `sid_springboard_set_icon_state` | `sid_error_t sid_springboard_set_icon_state(sid_springboard_t *springboard, plist_t state)` |
| `sid_springboard_get_icon_png` | `sid_error_t sid_springboard_get_icon_png(sid_springboard_t *springboard, const char *bundle_id, void **png, uint64_t *size)` |
| `sid_springboard_get_wallpaper_png` | `sid_error_t sid_springboard_get_wallpaper_png(sid_springboard_t *springboard, void **png, uint64_t *size)` |

## syslog

Header: `include/simpleidevice/syslog.h`

| Function | Signature |
| --- | --- |
| `sid_syslog_new` | `sid_error_t sid_syslog_new(sid_device_t *device, sid_syslog_t **syslog)` |
| `sid_syslog_free` | `void sid_syslog_free(sid_syslog_t *syslog)` |
| `sid_syslog_start` | `sid_error_t sid_syslog_start(sid_syslog_t *syslog, sid_syslog_cb_t callback, void *user)` |
| `sid_syslog_stop` | `sid_error_t sid_syslog_stop(sid_syslog_t *syslog)` |
| `sid_syslog_receive` | `sid_error_t sid_syslog_receive(sid_syslog_t *syslog, char *buffer, uint32_t size, uint32_t *received, unsigned int timeout_ms)` |

## tunnel

Header: `include/simpleidevice/tunnel.h`

| Function | Signature |
| --- | --- |
| `sid_tunnel_create_rppairing` | `sid_error_t sid_tunnel_create_rppairing(const char *host, uint16_t port, const sid_rp_pairing_t *pairing, int timeout_ms, sid_tunnel_t **out)` |
| `sid_tunnel_create_core_device` | `sid_error_t sid_tunnel_create_core_device(struct sid_device *device, sid_tunnel_t **out)` |
| `sid_tunnel_rsd_port` | `uint16_t sid_tunnel_rsd_port(const sid_tunnel_t *tunnel)` |
| `sid_tunnel_free` | `void sid_tunnel_free(sid_tunnel_t *tunnel)` |

## zsign

Header: `include/simpleidevice/zsign.h`

| Function | Signature |
| --- | --- |
| `sid_zsign_sign` | `sid_error_t sid_zsign_sign(const char *input_path, const char *output_path, const sid_zsign_options_t *options)` |
