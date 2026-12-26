#[cfg(any(target_os = "macos", test))]
pub fn shell(argument: &str) -> String {
    format!("'{}'", argument.replace('\'', r#"'"'"'"#))
}

#[cfg(any(target_os = "macos", test))]
pub fn applescript(text: &str) -> String {
    format!("\"{}\"", text.replace('\\', "\\\\").replace('"', "\\\""))
}

#[cfg(any(windows, test))]
pub fn windows(argument: &str) -> String {
    let mut quoted = String::from('"');
    let mut backslashes = 0;
    for character in argument.chars() {
        match character {
            '\\' => backslashes += 1,
            '"' => {
                quoted.push_str(&"\\".repeat(backslashes + 1));
                backslashes = 0;
            }
            _ => backslashes = 0,
        }
        quoted.push(character);
    }
    quoted.push_str(&"\\".repeat(backslashes));
    quoted.push('"');
    quoted
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shell_arguments_cannot_leave_their_quotes() {
        assert_eq!(shell("/Users/a b/x"), "'/Users/a b/x'");
        assert_eq!(shell("it's; rm"), r#"'it'"'"'s; rm'"#);
    }

    #[test]
    fn applescript_strings_escape_quotes_and_backslashes() {
        assert_eq!(applescript(r#"say "hi" \"#), r#""say \"hi\" \\""#);
    }

    #[test]
    fn windows_arguments_follow_the_command_line_rules() {
        assert_eq!(windows(r"C:\Users\a b\out"), r#""C:\Users\a b\out""#);
        assert_eq!(windows(r"C:\folder\"), r#""C:\folder\\""#);
        assert_eq!(windows(r#"a\"b"#), r#""a\\\"b""#);
    }
}
