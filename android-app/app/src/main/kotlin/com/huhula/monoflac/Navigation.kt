package com.huhula.monoflac

import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import com.huhula.monoflac.ui.main.MainScreen
import com.huhula.monoflac.ui.main.MainScreenViewModel

@Composable
fun MainNavigation(viewModel: MainScreenViewModel) {
    MainScreen(
        viewModel = viewModel,
        modifier = Modifier.fillMaxSize().safeDrawingPadding()
    )
}
