{
	"strs": {
		"default_site_name": "Isabelle TS",
		"default_site_logo": "/logo.png",
		"default_licensed_to": "Isabelle Test Suite",
		"default_language": "en",
		"user_role_prefix": "role_is_"
	},
	"strstrs": {
		"public_settings": {
			"1": "site_name"
		},
		"collections": {
			"1": "user",
			"2": "note",
			"3": "api_token"
		},
		"collection_scope": {
			"1": "note:read:read",
			"2": "note:write:write"
		},
		"item_pre_edit_hook": {
			"1": "user:security_password_challenge_pre_edit_hook",
			"2": "user:security_check_unique_login_email"
		},
		"itm_list_filter_hook": {
			"1": "security_itm_filter_hook"
		},
		"collection_read_hook": {
			"1": "security_collection_read_hook"
		},
		"otp_hook": {
			"1": "security_otp_send_email"
		}
	}
}
