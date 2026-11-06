package com.huhula.monoflac.ui.main

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import com.huhula.monoflac.ui.theme.MonoFLACTheme
import org.junit.Before
import org.junit.Rule
import org.junit.Test

/** UI tests for [com.huhula.monoflac.ui.main.MainScreen]. */
class MainScreenTest {

    @get:Rule
    val composeTestRule = createAndroidComposeRule<ComponentActivity>()

    @Before
    fun setup() {
        composeTestRule.setContent {
            MonoFLACTheme {
                MainScreen()
            }
        }
    }

    @Test
    fun titleAndTabs_exist() {
        composeTestRule.onNodeWithText("MonoFLAC").assertExists()
        composeTestRule.onNodeWithText("PLAYLIST (0)").assertExists()
        composeTestRule.onNodeWithText("SYNCED LYRICS (.lrc)").assertExists()
    }
}
