#!/usr/bin/env ruby
# Only run on trusted application tables: Ruby table files contain executable code.
require "json"

abort "Usage: ruby convert_table.rb trusted-ApplicationTable.rb > ApplicationTable.yaml" unless ARGV.length == 1

path = File.expand_path(ARGV.fetch(0))
table_module = Module.new
table_module.module_eval(File.read(path), path)

table = {}
table_module.constants(false).sort.each do |name|
  text = name.to_s
  unless text.match?(/\A(?:FileInfo|VariantStrings|(?:PFX_)?[A-Za-z0-9]{3})\z/)
    abort "Unsupported table constant #{text}"
  end
  value = table_module.const_get(name, false)
  abort "#{text} must be a Hash" unless value.is_a?(Hash)
  table[text] = value
end
abort "No application table sections found" if table.empty?
puts JSON.pretty_generate(table)
