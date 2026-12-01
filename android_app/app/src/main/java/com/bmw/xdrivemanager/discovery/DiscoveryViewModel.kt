package com.bmw.xdrivemanager.discovery

import android.app.Application
import android.content.Context
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

/**
 * ViewModel managing the lifecycle, StateFlow, and auto-connect settings of HeadUnitDiscoveryManager.
 */
class DiscoveryViewModel(application: Application) : AndroidViewModel(application) {

    companion object {
        private const val PREFS_NAME = "bmw_discovery_prefs"
        private const val KEY_AUTO_CONNECT = "key_auto_connect"
    }

    private val discoveryManager = HeadUnitDiscoveryManager(application.applicationContext)
    private val sharedPrefs = application.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    private val _discoveryState = MutableStateFlow<DiscoveryState>(DiscoveryState.Idle)
    val discoveryState: StateFlow<DiscoveryState> = _discoveryState.asStateFlow()

    private val _isAutoConnectEnabled = MutableStateFlow(
        sharedPrefs.getBoolean(KEY_AUTO_CONNECT, true)
    )
    val isAutoConnectEnabled: StateFlow<Boolean> = _isAutoConnectEnabled.asStateFlow()

    private var scanJob: Job? = null

    init {
        // Automatically begin discovery when ViewModel is created
        startScan()
    }

    /**
     * Updates the auto-connect preference state and persists it.
     */
    fun setAutoConnectEnabled(enabled: Boolean) {
        _isAutoConnectEnabled.value = enabled
        sharedPrefs.edit().putBoolean(KEY_AUTO_CONNECT, enabled).apply()
    }

    /**
     * Starts or restarts network auto-discovery.
     */
    fun startScan(configuredIp: String? = null) {
        val previousJob = scanJob
        scanJob = viewModelScope.launch {
            previousJob?.cancelAndJoin() // Ensure previous flow's awaitClose finishes before new flow starts
            discoveryManager.startDiscovery(configuredIp).collect { state ->
                _discoveryState.value = state
            }
        }
    }

    /**
     * Stops current auto-discovery.
     */
    fun stopScan() {
        scanJob?.cancel()
        scanJob = null
        discoveryManager.stopDiscovery()
        _discoveryState.value = DiscoveryState.Idle
    }

    override fun onCleared() {
        super.onCleared()
        stopScan()
    }
}
