//===========================================================================
// Copyright (C) 2003 Radical Entertainment Ltd.  All rights reserved.
//
// Component:   CGuiScreenDisplay
//
// Description: Implementation of the CGuiScreenDisplay class.
//
// Authors:     Tony Chu
//
// Revisions		Date			Author	    Revision
//                  2003/06/16      TChu        Created for SRR2
//
//===========================================================================

//===========================================================================
// Includes
//===========================================================================
#include <presentation/gui/frontend/guiscreendisplay.h>
#include <presentation/gui/guimenu.h>

#include <data/config/gameconfigmanager.h>
#include <main/settingsfile.h>
#include <main/win32platform.h>
#include <pddi/gl/glshadow.hpp>
#include <memory/srrmemory.h>
#include <render/RenderFlow/renderflow.h>

#include <raddebug.hpp> // Foundation
#include <screen.h>
#include <page.h>
#include <group.h>
#include <text.h>
#include <FeText.h>

//===========================================================================
// Global Data, Local Data, Local Classes
//===========================================================================


const char* DISPLAY_MENU_ITEMS[] =
{
    "Resolution",
    "ColourDepth",
    "DisplayMode",
    "Gamma",
    "ApplyChanges",

    ""
};

const float SLIDER_ICON_SCALE = 0.5f;

// The Graphics row's presets, from the original look to everything on.
// "Custom" stands for whatever srr2.ini or the F-key toggles had set.
enum eGraphicsPreset
{
    GRAPHICS_CLASSIC,
    GRAPHICS_LOW,
    GRAPHICS_MEDIUM,
    GRAPHICS_HIGH,
    GRAPHICS_CUSTOM,

    NUM_GRAPHICS_PRESETS
};

const char* GRAPHICS_PRESET_NAMES[ NUM_GRAPHICS_PRESETS ] =
{
    "Classic", "Low", "Medium", "High", "Custom"
};

pglGraphicsSettings GraphicsPreset( int preset )
{
    pglGraphicsSettings settings;
    switch( preset )
    {
        case GRAPHICS_CLASSIC:
            settings.modern = false;
            settings.outlines = settings.cel = settings.screenEffects = settings.shadows = false;
            settings.occlusion = 0.0f;
            break;
        case GRAPHICS_LOW:
            settings.screenEffects = settings.shadows = false;
            settings.occlusion = 0.0f;
            break;
        case GRAPHICS_MEDIUM:
            settings.occlusion = 0.0f;
            break;
        default:
            break;
    }
    return settings;
}

bool SameGraphics( const pglGraphicsSettings& a, const pglGraphicsSettings& b )
{
    // In the classic renderer the other options have no effect.
    if( !a.modern || !b.modern )
        return a.modern == b.modern;
    return a.outlines == b.outlines && a.cel == b.cel && a.screenEffects == b.screenEffects &&
           a.shadows == b.shadows && (a.occlusion > 0.0f) == (b.occlusion > 0.0f);
}
constexpr Uint32 DISPLAY_PREVIEW_MS = 15000;

//===========================================================================
// Public Member Functions
//===========================================================================

//===========================================================================
// CGuiScreenDisplay::CGuiScreenDisplay
//===========================================================================
// Description: Constructor.
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
CGuiScreenDisplay::CGuiScreenDisplay
(
    Scrooby::Screen* pScreen,
    CGuiEntity* pParent
)
:   CGuiScreen( pScreen, pParent, GUI_SCREEN_ID_DISPLAY ),
    m_pMenu( NULL ),
    m_changedGamma( false )
{
MEMTRACK_PUSH_GROUP( "CGuiScreenDisplay" );
    // Retrieve the Scrooby drawing elements.
    //
    Scrooby::Page* pPage = m_pScroobyScreen->GetPage( "Display" );
    rAssert( pPage != NULL );

    // Create a menu.
    //
    m_pMenu = new CGuiMenu( this, NUM_MENU_ITEMS );
    rAssert( m_pMenu != NULL );

    // Add menu items
    //
    char itemName[ 32 ];

    for( int i = 0; i < MENU_ITEM_GAMMA; i++ )
    {
        Scrooby::Group* group = pPage->GetGroup( DISPLAY_MENU_ITEMS[ i ] );
        rAssert( group != NULL );

        sprintf( itemName, "%s_Value", DISPLAY_MENU_ITEMS[ i ] );
        Scrooby::Text* pTextValue = group->GetText( itemName );
        if( auto* text = dynamic_cast<FeText*>( pTextValue ) )
        {
            if( i == MENU_ITEM_DISPLAY_MODE && text->GetNumOfStrings() == 2 )
                text->AddHardCodedString( "Borderless" );

            // 16 and 32 bit colour made no difference on modern displays;
            // the row now picks a graphics preset instead.
            if( i == MENU_ITEM_GRAPHICS )
            {
                for( int value = 0; value < NUM_GRAPHICS_PRESETS; ++value )
                {
                    if( value < text->GetNumOfStrings() )
                        text->SetString( value, GRAPHICS_PRESET_NAMES[ value ], 0u );
                    else
                        text->AddHardCodedString( GRAPHICS_PRESET_NAMES[ value ] );
                }
                if( Scrooby::Text* label = group->GetText( DISPLAY_MENU_ITEMS[ i ] ) )
                    label->SetString( 0, "Graphics" );
            }

            if( i == MENU_ITEM_RESOLUTION )
            {
                const char* resolutions[] = {
                    "640x480", "800x600", "1024x768", "1152x864", "1280x1024", "1600x1200",
                    "1920x1080", "2560x1440", "3840x2160", "5120x2880", "7680x4320"
                };
                for( int value = text->GetNumOfStrings(); value <= Win32Platform::Res_7680x4320; ++value )
                    text->AddHardCodedString( resolutions[value] );
            }
        }

        sprintf( itemName, "%s_ArrowL", DISPLAY_MENU_ITEMS[ i ] );
        Scrooby::Sprite* pLArrow = group->GetSprite( itemName );

        sprintf( itemName, "%s_ArrowR", DISPLAY_MENU_ITEMS[ i ] );
        Scrooby::Sprite* pRArrow = group->GetSprite( itemName );

        m_pMenu->AddMenuItem( group->GetText( DISPLAY_MENU_ITEMS[ i ] ),
                              pTextValue,
                              NULL,
                              NULL,
                              pLArrow,
                              pRArrow,
                              SELECTION_ENABLED | VALUES_WRAPPED | TEXT_OUTLINE_ENABLED );
    }

    // Add the gamma slider
    Scrooby::Group* pgroup = pPage->GetGroup( "Gamma" );
    rAssert(pgroup  != NULL );

    Scrooby::Text* pText = pgroup->GetText( "Gamma" );

    Scrooby::Group* sliderGroup = pgroup->GetGroup( "Gamma_Slider" );
    rAssert( sliderGroup != NULL );

    sliderGroup->ResetTransformation();

    m_pMenu->AddMenuItem( pText,
                          NULL,
                          NULL,
                          sliderGroup->GetSprite( "Gamma_Slider" ),
                          NULL,
                          NULL,
                          SELECTION_ENABLED | VALUES_WRAPPED | TEXT_OUTLINE_ENABLED );

    m_pMenu->GetMenuItem( MENU_ITEM_GAMMA )->m_slider.m_type = Slider::HORIZONTAL_SLIDER_ABOUT_CENTER;

    Scrooby::Sprite* soundOnIcon = pgroup->GetSprite( "Gamma_Icon" );
    soundOnIcon->ScaleAboutCenter( SLIDER_ICON_SCALE );

    // Add the apply changes button

    pgroup = pPage->GetGroup( "Menu" );
    rAssert( pgroup != NULL );

    m_applyText = pgroup->GetText( "ApplyChanges" );
    m_applyLabel = m_applyText->GetString( 0 );
    m_pMenu->AddMenuItem( m_applyText );

MEMTRACK_POP_GROUP("CGuiScreenDisplay");
}


//===========================================================================
// CGuiScreenDisplay::~CGuiScreenDisplay
//===========================================================================
// Description: Destructor.
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
CGuiScreenDisplay::~CGuiScreenDisplay()
{
    if( m_pMenu != NULL )
    {
        delete m_pMenu;
        m_pMenu = NULL;
    }
}


//===========================================================================
// CGuiScreenDisplay::HandleMessage
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenDisplay::HandleMessage
(
	eGuiMessage message, 
	unsigned int param1,
	unsigned int param2 
)
{
    if( m_state == GUI_WINDOW_STATE_RUNNING )
    {
        if( m_previewActive )
        {
            if( message == GUI_MSG_CONTROLLER_BACK )
            {
                FinishPreview( false );
                return;
            }
            if( message == GUI_MSG_CONTROLLER_SELECT ||
                (message == GUI_MSG_MENU_SELECTION_MADE && param1 == MENU_ITEM_APPLY_CHANGES) )
            {
                FinishPreview( true );
                return;
            }
            if( message == GUI_MSG_UPDATE )
            {
                if( SDL_TICKS_PASSED( SDL_GetTicks(), m_previewDeadline ) )
                    FinishPreview( false );
                else
                    UpdatePreviewLabel();
            }
            else if( IsControllerMessage( message ) )
            {
                return;
            }
        }

        switch( message )
        {
            case GUI_MSG_MENU_SELECTION_MADE:
            {
                switch( param1 )
                {
                    case MENU_ITEM_APPLY_CHANGES:
                    {
                        ApplySettings();
                        break;
                    }
                }
                break;
            }
            case GUI_MSG_MENU_SELECTION_VALUE_CHANGED:
            {
                rAssert( m_pMenu );
                GuiMenuItem* currentItem = m_pMenu->GetMenuItem( param1 );
                rAssert( currentItem );

                switch( param1 )
                {
                    case MENU_ITEM_GRAPHICS:
                    {
                        ApplyGraphicsPreset( m_pMenu->GetSelectionValue( MENU_ITEM_GRAPHICS ) );
                        break;
                    }
                    case MENU_ITEM_GAMMA:
                    {
                        float gamma = 2 * currentItem->m_slider.m_value + 0.5f;
                        GetRenderFlow()->SetGamma( gamma );
                        m_changedGamma = true;

                        break;
                    }
                }
                break;
            }
        }

        // relay message to menu
        if( m_pMenu != NULL )
        {
            m_pMenu->HandleMessage( message, param1, param2 );
        }
    }

	// Propogate the message up the hierarchy.
	//
	CGuiScreen::HandleMessage( message, param1, param2 );
}

//===========================================================================
// CGuiScreenDisplay::InitIntro
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenDisplay::InitIntro()
{
    m_applyText->SetString( 0, m_applyLabel );
    m_customGraphics = pglGetGraphicsSettings();
    RefreshDisplaySelections();

    GuiMenuItem* menuItem = m_pMenu->GetMenuItem( MENU_ITEM_GAMMA );
    rAssert( menuItem );
    menuItem->m_slider.SetValue( ( GetRenderFlow()->GetGamma() - 0.5f ) / 2.0f );
}


//===========================================================================
// CGuiScreenDisplay::InitRunning
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenDisplay::InitRunning()
{
}


//===========================================================================
// CGuiScreenDisplay::InitOutro
//===========================================================================
// Description: 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenDisplay::InitOutro()
{
    if( m_previewActive )
        FinishPreview( false );

    if( m_changedGraphics )
    {
        SaveGraphicsSettings();
        m_changedGraphics = false;
    }

    // Save the config if we've changed the gamma settings
    if( m_changedGamma )
    {
        GetGameConfigManager()->SaveConfigFile();
        m_changedGamma = false;
    }
}


//---------------------------------------------------------------------
// Private Functions
//---------------------------------------------------------------------

//===========================================================================
// CGuiScreenDisplay::ApplySettings
//===========================================================================
// Description: Applies the current display settings to teh game. 
//
// Constraints:	None.
//
// Parameters:	None.
//
// Return:      N/A.
//
//===========================================================================
void CGuiScreenDisplay::ApplySettings()
{
    auto* platform = Win32Platform::GetInstance();
    const auto resolution = static_cast<Win32Platform::Resolution>( m_pMenu->GetSelectionValue( MENU_ITEM_RESOLUTION ) );
    const int bpp = platform->GetBPP();
    const auto mode = static_cast<Win32Platform::DisplayMode>( m_pMenu->GetSelectionValue( MENU_ITEM_DISPLAY_MODE ) );

    if( resolution == platform->GetDisplayedResolution() && bpp == platform->GetBPP() && mode == platform->GetDisplayMode() )
    {
        m_applyText->SetString( 0, m_applyLabel );
        GetGameConfigManager()->SaveConfigFile();
        m_changedGamma = false;
        return;
    }
    m_previousResolution = platform->GetResolution();
    m_previousBpp = platform->GetBPP();
    m_previousMode = platform->GetDisplayMode();

    if( !platform->SetResolution( resolution, bpp, mode ) )
    {
        RefreshDisplaySelections();
        m_applyText->SetString( 0, "Mode unavailable" );
        return;
    }

    m_previewActive = true;
    m_previewDeadline = SDL_GetTicks() + DISPLAY_PREVIEW_MS;
    m_previewSeconds = 0;
    UpdatePreviewLabel();
}

void CGuiScreenDisplay::RefreshDisplaySelections()
{
    const auto* platform = Win32Platform::GetInstance();
    m_pMenu->SetSelectionValue( MENU_ITEM_RESOLUTION, platform->GetDisplayedResolution() );
    m_pMenu->SetSelectionValue( MENU_ITEM_GRAPHICS, CurrentGraphicsPreset() );
    m_pMenu->SetSelectionValue( MENU_ITEM_DISPLAY_MODE, platform->GetDisplayMode() );
}

void CGuiScreenDisplay::FinishPreview( bool keep )
{
    m_previewActive = false;
    m_applyText->SetString( 0, m_applyLabel );
    if( keep )
    {
        GetGameConfigManager()->SaveConfigFile();
        m_changedGamma = false;
        return;
    }
    auto* platform = Win32Platform::GetInstance();
    if( !platform->SetResolution( static_cast<Win32Platform::Resolution>( m_previousResolution ),
                                 m_previousBpp,
                                 static_cast<Win32Platform::DisplayMode>( m_previousMode ) ) )
        platform->SetResolution( Win32Platform::Res_800x600, 32, Win32Platform::DisplayWindowed );
    RefreshDisplaySelections();
}

void CGuiScreenDisplay::UpdatePreviewLabel()
{
    const Uint32 now = SDL_GetTicks();
    const unsigned int seconds = SDL_TICKS_PASSED( now, m_previewDeadline )
        ? 0 : (m_previewDeadline - now + 999) / 1000;
    if( seconds != m_previewSeconds )
    {
        m_previewSeconds = seconds;
        char label[32];
        snprintf( label, sizeof( label ), "Keep changes (%us)", seconds );
        m_applyText->SetString( 0, label );
    }
}

int CGuiScreenDisplay::CurrentGraphicsPreset() const
{
    const pglGraphicsSettings current = pglGetGraphicsSettings();
    for( int preset = GRAPHICS_CLASSIC; preset < GRAPHICS_CUSTOM; ++preset )
    {
        if( SameGraphics( current, GraphicsPreset( preset ) ) )
            return preset;
    }
    return GRAPHICS_CUSTOM;
}

void CGuiScreenDisplay::ApplyGraphicsPreset( int preset )
{
    pglSetGraphicsSettings( preset == GRAPHICS_CUSTOM ? m_customGraphics : GraphicsPreset( preset ) );
    m_changedGraphics = true;
}

// Writes the renderer options to srr2.ini, so they stay the same next time.
void CGuiScreenDisplay::SaveGraphicsSettings()
{
    const pglGraphicsSettings settings = pglGetGraphicsSettings();
    char occlusion[16];
    snprintf( occlusion, sizeof( occlusion ), "%.2f", settings.occlusion );
    SaveSetting( "RENDERER", settings.modern ? "modern" : "classic" );
    SaveSetting( "OUTLINES", settings.outlines ? "1" : "0" );
    SaveSetting( "CEL", settings.cel ? "1" : "0" );
    SaveSetting( "POST", settings.screenEffects ? "1" : "0" );
    SaveSetting( "SHADOWS", settings.shadows ? "1" : "0" );
    SaveSetting( "AO", occlusion );
}
